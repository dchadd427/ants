// Touch controls in the application (touch_control.hpp is the model): the fingers of a touch screen in, the mouse events and the pan and zoom of the map view out. SDL's own touch-to-mouse
// emulation is off (Application::init), so every finger comes here as SDL_EVENT_FINGER_DOWN / SDL_EVENT_FINGER_MOTION / SDL_EVENT_FINGER_UP, in coordinates that SDL's renderer has already put on the logical canvas
// (0 .. 1 over the whole canvas); what the model says is queued and the event loop (Application::handle_events) does it in order, as mouse events through the very code that the mouse uses.

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ants_app/application.hpp"
#include "ants_app/sdl_platform.hpp"
#include "ants_app/touch_feedback.hpp"

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>
  #include <emscripten/html5.h>

// A short buzz where the browser has one (Android's Chrome; an iPhone's Safari has none): never required, and nothing here can throw. (EM_JS and not EM_ASM: see application_sim.cpp.)
extern "C" {
EM_JS(int, ants_touch_ui, (), {
    if (window.antsVirtualPad && window.antsVirtualPad.get()) return -1;
    if (window.antsTouchToolsHosted && window.antsTouchToolsHosted()) return -1;
    return navigator.maxTouchPoints > 0 ? 1 : 0;
});
EM_JS(int, ants_touch_inset, (int left), {
    var canvas = document.getElementById('canvas');
    if (!canvas) return 0;
    var style = getComputedStyle(canvas);
    return Math.ceil(parseFloat(style.getPropertyValue(left ? '--ants-touch-left' : '--ants-touch-right')) || 0);
});
EM_JS(void, ants_touch_buzz, (int milliseconds), {
    try { if (navigator.vibrate) navigator.vibrate(milliseconds); } catch (e) {}
});
}
#endif

namespace ants::app {

// What a finger that goes down here is: the map view of a match with nothing open over it waits to be understood, the minimap and everything else is a mouse at once
TouchZone Application::touch_zone_at(double x, double y) const {
    if (!touch_view_open()) return TouchZone::Direct;
    const int32_t px = static_cast<int32_t>(std::floor(std::clamp(x, -1.0e6, 1.0e6)));
    const int32_t py = static_cast<int32_t>(std::floor(std::clamp(y, -1.0e6, 1.0e6)));
    if (hud_.over_minimap(px, py)) return TouchZone::Minimap;
    if (hud_.over_map(px, py)) return TouchZone::Map;
    return TouchZone::Direct;
}

// Two fingers pan and zoom where the wheel zooms (view_zoom_allowed): a match, the map view under their middle point, no dialog or page, no results, no press held but the first finger's own on
// the map (the gesture ends that one). The pointer's being "outside" is a mouse's business: every lifted finger leaves it so.
bool Application::touch_two_fingers_allowed(double x, double y) const {
    if (!touch_view_open() || !hud_.view_gesture_allowed()) return false;
    return hud_.over_map(static_cast<int32_t>(std::floor(std::clamp(x, -1.0e6, 1.0e6))), static_cast<int32_t>(std::floor(std::clamp(y, -1.0e6, 1.0e6))));
}

// Snapshot the drag policy on landing. A second finger can still take over for pinch.
bool Application::touch_one_finger_pan_allowed() const {
    return touch_view_open() && (replay_mode_ || hud_.view_only() || tool_ == TouchTool::Pan) && hud_.view_gesture_allowed();
}

// The match is on the screen with nothing over it (no results, no dialog): its HUD holds the presses that a cancel ends. A network match's catch-up screen is this too, though no match is drawn.
bool Application::touch_match_screen() const {
    return !disconnect_modal_ && renderer_ != nullptr && state_ == AppState::Playing && !scorecard_.is_open() && (!hud_.is_modal_open() || hud_.countdown_takes_camera());      // (the countdown card lets the player look around)
}

// Does the press that a finger made hold something? On the match screen the HUD says: a button, the minimap or the chat log took it, or nothing did (the frame, a blank part of the panel: the
// press goes nowhere). On a dialog or another screen it is that screen's own, and whatever it is it counts as held.
bool Application::touch_press_held() const {
    if (!touch_match_screen()) return true;
    return hud_.is_input_captured() || hud_.chat_dragging();
}

// The map view is open to touches: the match screen, and not its catch-up picture (every mouse path is shut there as well: nothing may pan, zoom, wait for a hold or buzz over it)
bool Application::touch_view_open() const {
    return touch_match_screen() && !catch_up_screen_active();
}

// The picture's pixels for one CSS pixel of the game box and for one device pixel. The page's box is what the browser shows the canvas in (its CSS size, which Emscripten's SDL reads as its window's); on a
// desktop the window's size in points stands for it (and the output's size in pixels for the device's).
Application::CanvasDensity Application::canvas_density() const {
    const double canvas_w = renderer_ ? static_cast<double>(renderer_->canvas_w()) : static_cast<double>(ScreenLayout::kClassicWidth);
    double per_css = 1.0;
    double per_device = 1.0;
#if defined(__EMSCRIPTEN__)
    double css_w = 0.0;
    double css_h = 0.0;
    if (emscripten_get_element_css_size("#canvas", &css_w, &css_h) == EMSCRIPTEN_RESULT_SUCCESS && css_w > 0.0) {
        per_css = canvas_w / css_w;
        const double ratio = emscripten_get_device_pixel_ratio();
        per_device = ratio > 0.0 ? per_css / ratio : per_css;
    }
#else
    int window_w = 0;
    int window_h = 0;
    if (window_ != nullptr) SDL_GetWindowSize(window_, &window_w, &window_h);
    const double canvas_h = renderer_ ? static_cast<double>(renderer_->canvas_h()) : static_cast<double>(ScreenLayout::kClassicHeight);
    if (window_w > 0 && window_h > 0 && canvas_w > 0.0 && canvas_h > 0.0) {
        const double scale = std::min(static_cast<double>(window_w) / canvas_w, static_cast<double>(window_h) / canvas_h);     // (SDL's logical size: the largest scale that fits)
        per_css = 1.0 / scale;
        int32_t out_w = 0;
        int32_t out_h = 0;
        if (renderer_ && renderer_->get_output_size(out_w, out_h) && out_w > 0) {
            per_device = per_css * static_cast<double>(window_w) / static_cast<double>(out_w);
        } else {
            per_device = per_css;
        }
    }
#endif
    return CanvasDensity{per_css, per_device};
}

// 8 CSS pixels of the game box on the glass (Android's own touch slop is 8 dp), at least 6 device pixels, in picture pixels
double Application::touch_slop() const {
    const CanvasDensity density = canvas_density();
    return touch::slop_pixels(density.per_css, density.per_device);
}

bool Application::pan_view(int32_t dx, int32_t dy) {
    if (!renderer_ || state_ != AppState::Playing || controller_cursor_active() || replay_camera_locked()) return false;
    ViewportCamera& camera = renderer_->camera();
    const float before_x = camera.x;
    const float before_y = camera.y;
    camera.scroll_screen(-dx, -dy, current_level_.width(), current_level_.height());
    const bool moved = camera.x != before_x || camera.y != before_y;
    if (moved && replay_mode_) {                              // two fingers moving the view of a replay take the camera; the pixel or two that a pinch drifts do not (what is panned within 300 ms adds up)
        constexpr double kTakePixels = 10.0;
        const double now = auto_camera_.now_ms();
        camera_pan_px_ = (now - camera_pan_at_ms_ > 300.0 ? 0.0 : camera_pan_px_) + std::abs(dx) + std::abs(dy);
        camera_pan_at_ms_ = now;
        if (camera_pan_px_ >= kTakePixels) take_camera();
    }
    return moved;
}

void Application::cancel_touch() {
    // Web calls ants_touch_cancel() before every new first finger to clear stale lost-lift touches;
    // preserve an armed/locked Box Select or Paint tool when no active finger or pill press is being canceled.
    const bool active = touch_.fingers() > 0 || pressed_tool_ != TouchTool::Pan;
    pressed_tool_ = TouchTool::Pan;
    if (active && !tool_locked_) tool_ = TouchTool::Pan;
    last_tap_ant_ = 0;
    queue_touch(touch_.cancel());
}

Uint32 Application::touch_cancel_event_type() noexcept {
    static const Uint32 type = SDL_RegisterEvents(1);
    return type;
}

// An event of its own type waits in SDL's queue behind the finger events that are already there; the event loop cancels when it comes out of it (handle_events)
void Application::cancel_touch_queued() {
    const Uint32 type = touch_cancel_event_type();
    if (type != static_cast<Uint32>(-1)) {
        SDL_Event event;
        SDL_zero(event);
        event.type = type;
        if (SDL_PushEvent(&event) == 1) return;
    }
    cancel_touch();
}

void Application::queue_touch(const TouchControl::Actions& actions) {
    touch_queue_.insert(touch_queue_.end(), actions.begin(), actions.end());
}

bool Application::counts_as_finger(SDL_TouchID device, SDL_TouchDeviceType kind) noexcept {
    if (device == SDL_MOUSE_TOUCHID) return false;                         // a platform's own touch made from the mouse
    return kind != SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE && kind != SDL_TOUCH_DEVICE_INDIRECT_RELATIVE;     // a trackpad's touches are not places on the picture (an unknown device, which a test's is, counts)
}

// A finger's event: its place (SDL gives it as a fraction of the canvas, the renderer's logical size having been taken off already) in the picture's pixels, and its time (SDL's own ticks)
void Application::feed_touch(const SDL_TouchFingerEvent& finger) {
    if (!counts_as_finger(finger.touchID, SDL_GetTouchDeviceType(finger.touchID))) return;
    if (!renderer_) return;
    update_picture();
    double logical_x = static_cast<double>(finger.x) * static_cast<double>(renderer_->canvas_w());
    double logical_y = static_cast<double>(finger.y) * static_cast<double>(renderer_->canvas_h());
    if (!renderer_->handles_event_scaling() && window_ != nullptr) {
        int win_w = 0;
        int win_h = 0;
        SDL_GetWindowSize(window_, &win_w, &win_h);
        if (win_w > 0 && win_h > 0) {
            float lx = 0.0f;
            float ly = 0.0f;
            renderer_->window_to_logical(finger.x * static_cast<float>(win_w), finger.y * static_cast<float>(win_h), lx, ly);
            logical_x = static_cast<double>(lx);
            logical_y = static_cast<double>(ly);
        }
    }
    const double x = std::clamp(logical_x - static_cast<double>(picture_.x), 0.0, std::max(0.0, static_cast<double>(picture_.w) - 0.001));
    const double y = std::clamp(logical_y - static_cast<double>(picture_.y), 0.0, std::max(0.0, static_cast<double>(picture_.h) - 0.001));
    const int32_t px = static_cast<int32_t>(x);
    const int32_t py = static_cast<int32_t>(y);
    if (pressed_tool_ != TouchTool::Pan) {
        if (finger.fingerID != pill_finger_ || finger.touchID != pill_device_) return;
        const bool inside = touch_tools_available() && touch_pill_rect(pressed_tool_ == TouchTool::Paint).contains(px, py);
        if (!inside || finger.type == SDL_EVENT_FINGER_UP) {
            if (inside && (pressed_tool_ != TouchTool::Paint || touch_can_paint())) {
                tool_locked_ = sdl::event_ms(finger.timestamp) - pill_down_ >= 400u;
                tool_ = !tool_locked_ && tool_ == pressed_tool_ ? TouchTool::Pan : pressed_tool_;
                touch_feedback();
            }
            pressed_tool_ = TouchTool::Pan;
        }
        return;
    }
    if (finger.type == SDL_EVENT_FINGER_DOWN) {
        touch_seen_ = true;
        if (tool_ == TouchTool::Paint && !touch_can_paint()) {
            tool_ = TouchTool::Pan;
            tool_locked_ = false;
        }
        if (touch_.fingers() == 0 && touch_tools_available()) {
            const bool paint = touch_can_paint();
            if (!paint && tool_ == TouchTool::Paint) {
                tool_ = TouchTool::Pan;
                tool_locked_ = false;
            }
            if (touch_pill_rect(false).contains(px, py)) pressed_tool_ = TouchTool::Box;
            else if (paint && touch_pill_rect(true).contains(px, py)) pressed_tool_ = TouchTool::Paint;
            if (pressed_tool_ != TouchTool::Pan) {
                pill_device_ = finger.touchID;
                pill_finger_ = finger.fingerID;
                pill_down_ = sdl::event_ms(finger.timestamp);
                last_tap_ant_ = 0;
                return;
            }
        }
        if (touch_.fingers() != 0 || touch_zone_at(x, y) != TouchZone::Map) last_tap_ant_ = 0;
    }
    switch (finger.type) {
        case SDL_EVENT_FINGER_DOWN:
            touch_.set_slop(touch_slop());
            queue_touch(touch_.finger_down(static_cast<int64_t>(finger.touchID), static_cast<int64_t>(finger.fingerID), x, y, sdl::event_ms(finger.timestamp)));
            break;
        case SDL_EVENT_FINGER_MOTION:
            queue_touch(touch_.finger_motion(static_cast<int64_t>(finger.touchID), static_cast<int64_t>(finger.fingerID), x, y, sdl::event_ms(finger.timestamp)));
            break;
        case SDL_EVENT_FINGER_UP:
            queue_touch(touch_.finger_up(static_cast<int64_t>(finger.touchID), static_cast<int64_t>(finger.fingerID), x, y, sdl::event_ms(finger.timestamp)));
            break;
        default:
            break;
    }
}

// A press that waited on the map view reaches the game only now. If the screen has changed meanwhile (a dialog opened over the map, the results came up) it would land on whatever is there: it ends.
bool Application::touch_late_press_still_fits(const TouchAction& action) const {
    return touch_zone_at(static_cast<double>(action.x), static_cast<double>(action.y)) == TouchZone::Map;
}

// The next queued action. A mouse event is returned as the event that SDL's emulation made of a touch (`which` is SDL_TOUCH_MOUSEID: a lifted finger takes the pointer away, pointer_gone_after), in the
// canvas's coordinates (the loop takes the picture's corner off again); everything else is done here and false is returned.
bool Application::take_touch_event(SDL_Event& event) {
    const TouchAction action = touch_queue_.front();
    touch_queue_.pop_front();
    using Kind = TouchAction::Kind;
    if (action.tool_finished || action.kind == Kind::Cancel) {
        if (!tool_locked_) tool_ = TouchTool::Pan;
        last_tap_ant_ = 0;
    }
    if (action.kind == Kind::Pan || action.kind == Kind::HoldFired) last_tap_ant_ = 0;
    switch (action.kind) {
        case Kind::Motion:
        case Kind::LeftDown:
        case Kind::LeftUp:
        case Kind::RightDown:
        case Kind::RightUp: {
            if (action.late && !touch_late_press_still_fits(action)) {
                (void)touch_.cancel();                                     // (the finger's press is not made, and nothing of the finger is kept)
                touch_queue_.clear();
                return false;
            }
            SDL_zero(event);
            const Uint32 window_id = window_ != nullptr ? SDL_GetWindowID(window_) : 0u;
            const int32_t x = action.x + picture_.x;
            const int32_t y = action.y + picture_.y;
            if (action.kind == Kind::Motion) {
                event.type = SDL_EVENT_MOUSE_MOTION;
                event.motion.timestamp = sdl::ms_to_event_ns(action.at);
                event.motion.windowID = window_id;
                event.motion.which = SDL_TOUCH_MOUSEID;
                event.motion.x = static_cast<float>(x);
                event.motion.y = static_cast<float>(y);
            } else {
                const bool down = action.kind == Kind::LeftDown || action.kind == Kind::RightDown;
                event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                map_tap_ = action.map_tap;
                event.button.timestamp = sdl::ms_to_event_ns(action.at);
                event.button.windowID = window_id;
                event.button.which = SDL_TOUCH_MOUSEID;
                event.button.button = (action.kind == Kind::LeftDown || action.kind == Kind::LeftUp) ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
                event.button.down = down;
                event.button.clicks = 1;
                event.button.x = static_cast<float>(x);
                event.button.y = static_cast<float>(y);
            }
            return true;
        }
        default:
            run_touch_action(action);
            return false;
    }
}

void Application::run_touch_action(const TouchAction& action) {
    using Kind = TouchAction::Kind;
    switch (action.kind) {
        case Kind::Pan:
        case Kind::Zoom:
            if (!touch_view_open()) {                                       // a dialog or the results came up under the fingers: the gesture is over
                (void)touch_.cancel();
                break;
            }
            if (action.kind == Kind::Pan) pan_view(action.dx, action.dy);
            else set_zoom(action.level, action.x, action.y);
            break;
        case Kind::Cancel:
            hud_.cancel_press();                                            // (the match's own presses end with no act; where the HUD holds none this changes nothing)
            if (!touch_match_screen()) {                                    // a screen, a dialog or a page holds the press: it is let go of where no control is, so that no button fires (a button acts at a release inside it)
                TouchAction release;
                release.kind = action.right ? Kind::RightUp : Kind::LeftUp;
                release.x = 0;
                release.y = 0;
                release.at = action.at;
                touch_queue_.push_front(release);
            }
            pointer_outside_ = true;                                        // (no finger is the pointer now: no cursor, no edge scroll from where it was)
            pointer_left_explicitly_ = true;
            touch_pointer_lifted_ = true;
            break;
        case Kind::HoldFired:
            touch_feedback();
            break;
        default:
            break;
    }
}

void Application::touch_feedback() {
    ++touch_feedbacks_;
#if defined(__EMSCRIPTEN__)
    ants_touch_buzz(12);
#endif
}

bool Application::touch_tools_available() const {
    if (!touch_view_open() || game_menu_open_ || replay_mode_ || hud_.view_only() || hud_.is_modal_open() || potg_active_) return false;
#if defined(__EMSCRIPTEN__)
    const int ui = ants_touch_ui();
    return ui > 0 || (ui == 0 && touch_seen_);
#else
    return touch_seen_;
#endif
}

bool Application::touch_can_paint() {
    sim::AntType type{};
    return !hud_.get_selected_ant_ids().empty() && hud_.homogeneous_type(shown_world(), type) &&
           sim::supports_group_special_paint(type);
}

int Application::touch_tool_probe() {
    if (!touch_view_open() || game_menu_open_ || replay_mode_ || hud_.view_only() || hud_.is_modal_open() || potg_active_) {
        tool_ = TouchTool::Pan;
        tool_locked_ = false;
        return -1;
    }
    const bool can_paint = touch_can_paint();
    if (!can_paint && tool_ == TouchTool::Paint) {
        tool_ = TouchTool::Pan;
        tool_locked_ = false;
    }
    return static_cast<int>(tool_) | (tool_locked_ ? 4 : 0) | (can_paint ? 8 : 0) | (menu_settings_.touch_left ? 16 : 0);
}

int Application::touch_tool_set(int tool, bool locked) {
    if (!touch_view_open() || game_menu_open_ || replay_mode_ || hud_.view_only() || hud_.is_modal_open() || potg_active_) {
        tool_ = TouchTool::Pan;
        tool_locked_ = false;
        return -1;
    }
    TouchTool next = TouchTool::Pan;
    if (tool == 1) next = TouchTool::Box;
    else if (tool == 2 && touch_can_paint()) next = TouchTool::Paint;
    const bool next_locked = next != TouchTool::Pan && locked;
    const bool changed = next != tool_ || next_locked != tool_locked_;
    pressed_tool_ = TouchTool::Pan;
    tool_ = next;
    tool_locked_ = next_locked;
    last_tap_ant_ = 0;
    if (changed) touch_feedback();
    return touch_tool_probe();
}

// Compact edge-docked fallback pill for native touchscreens or when the web side rail is off.
// Keeps clear of the 3D HUD Tactical Map, top score/gear bar, and bottom-left chat chip.
LayoutRect Application::touch_pill_rect(bool paint) const {
    const auto view = hud_.layout().view();
    const double scale = canvas_density().per_css;
    const int32_t h = std::min(view.h / 9, std::max(30, static_cast<int32_t>(std::ceil(38.0 * scale))));
    const int32_t w = std::min(view.w / 4, h * 5 / 2);
    int32_t inset = 0;
#if defined(__EMSCRIPTEN__)
    inset = ants_touch_inset(menu_settings_.touch_left ? 1 : 0);
#endif
    const int32_t pad = std::min(view.w / 6, static_cast<int32_t>(std::ceil((10.0 + inset) * scale)));
    const int32_t gap = std::max(6, h / 5);
    const int32_t x = menu_settings_.touch_left ? view.x + pad : view.right() - pad - w;
    int32_t base_y = view.y + view.h * 2 / 3 - h / 2;
    if (hud_.modern_3d_hud()) {
        const auto& hl = hud_.hud_3d().layout();
        const int32_t min_y = (hl.top_bar.h > 0 ? hl.top_bar.bottom() : view.y) + gap;
        if (!menu_settings_.touch_left && hl.minimap_frame.h > 0) {
            base_y = std::max(min_y, hl.minimap_frame.y - gap - h);
        } else if (menu_settings_.touch_left && hl.chat_chip.h > 0) {
            base_y = std::max(min_y, hl.chat_chip.y - gap - h);
        } else {
            base_y = std::max(min_y, view.bottom() - pad - h);
        }
    }
    const int32_t y = std::max(view.y + gap, base_y - (paint ? h + gap : 0));
    return {x, y, w, h};
}

void Application::render_touch_tools(uint32_t now) {
    using assets::ColorRGBA;
    const bool can_paint = touch_can_paint();
    if (!can_paint && tool_ == TouchTool::Paint) {
        tool_ = TouchTool::Pan;
        tool_locked_ = false;
    }
    const auto capsule = [this](LayoutRect r, ColorRGBA color) {
        const int32_t radius = r.h / 2;
        for (int32_t y = 0; y < r.h; ++y) {
            const int32_t dy = radius - std::min(y, r.h - 1 - y) - 1;
            const int32_t dx = radius - static_cast<int32_t>(std::lround(std::sqrt(radius * radius - dy * dy)));
            renderer_->fill_rect(r.x + dx, r.y + y, r.w - 2 * dx, 1, color);
        }
    };
    const auto draw = [&](TouchTool tool, const std::string& name) {
        const auto r = touch_pill_rect(tool == TouchTool::Paint);
        const bool pressing = pressed_tool_ == tool;
        const bool active = tool_ == tool || pressing;
        const bool locked = pressing ? now - pill_down_ >= 400u : active && tool_locked_;
        const ColorRGBA gold{255, 211, 54, 255};
        const ColorRGBA white{248, 252, 251, 255};
        const ColorRGBA ink{10, 28, 34, 255};
        const int32_t border = std::max(2, r.h / (locked ? 10 : 20));
        capsule(r, locked ? gold : active ? white : ColorRGBA{119, 208, 201, 255});
        capsule({r.x + border, r.y + border, r.w - 2 * border, r.h - 2 * border},
                active && !locked ? ColorRGBA{104, 242, 215, 255} : ink);
        const ColorRGBA text = locked ? gold : active ? ink : white;
        const auto label = [&](const std::string& line, int32_t cy, int32_t height) {
            const int32_t cx = r.x + r.w / 2;
            if (!renderer_->draw_world_label(line, cx, cy - height / 2, r.w - r.h / 2, height, text)) {
                const auto font = height >= 16 ? FontSize::Px18 : FontSize::Px12;
                const int32_t width = std::min(r.w - r.h / 2, renderer_->get_text_width(line, font));
                renderer_->draw_text_squeezed(line, cx - width / 2, cy - font_cell_height(font) / 2, text, font, width);
            }
        };
        label(name, r.y + (active ? r.h / 3 : r.h / 2), r.h / 4);
        if (active) label(locked ? "LOCKED" : "ONCE", r.y + r.h * 2 / 3, r.h / 5);
    };
    draw(TouchTool::Box, "Box Select");
    if (can_paint) draw(TouchTool::Paint, "Paint");
}

// The ring closes around a finger that waits to become a hold, and a pulse goes out where one fired: drawn only while the model has one to show (and only over the map view of a match,
// nothing open over it), so that no other picture changes; the renderer keeps what is drawn inside the picture
void Application::render_touch_feedback() {
    if (!touch_view_open()) return;
    const uint32_t now = touch_now();
    if (touch_tools_available()) render_touch_tools(now);
    std::optional<TouchControl::Mark> ring = touch_.ring(now);
    std::optional<TouchControl::Mark> pulse = touch_.pulse(now);
    if (!ring && !pulse) return;
    // Keep edge-of-screen long-press rings comfortably inside the picture bounds on phones/tablets.
    const double slop = touch_.slop();
    const double pad = std::min(touch::ring_end_radius(slop), std::min(static_cast<double>(picture_.w), static_cast<double>(picture_.h)) * 0.25);
    const auto clamp_mark = [this, pad](std::optional<TouchControl::Mark>& m) {
        if (!m || picture_.w <= 0 || picture_.h <= 0) return;
        const double max_x = std::max(pad, static_cast<double>(picture_.w) - 1.0 - pad);
        const double max_y = std::max(pad, static_cast<double>(picture_.h) - 1.0 - pad);
        m->x = std::clamp(m->x, pad, max_x);
        m->y = std::clamp(m->y, pad, max_y);
    };
    clamp_mark(ring);
    clamp_mark(pulse);
    draw_touch_feedback(*renderer_, ring, pulse, slop);
}

// ---- A phone's keyboard for the match's chat box (docs/TOUCH.md "The chat box and the on-screen keyboard"). A phone has no keyboard that SDL hears, so
// the page (web/shell.html, ANTS_CHAT) keeps a real text field that it focuses when a finger taps a box (the browser opens its keyboard only for a field that a tap focuses) and mirrors what is
// typed into the game's own line through ants_chat_do. The game stays the authority: the chat line is the HUD's (printable ASCII, at most 100 characters, nothing while a dialog is open or the
// option is off), Enter is the key press of a keyboard's, and the simulation, the
// network and the hashes never see any of it. (The exports are in this file because the file that nothing else refers to is left out of the static library's link.)

namespace {
// An Enter key press through SDL's queue, as a keyboard makes it (it is dealt with in the next frame)
void push_return_key() {
    for (const SDL_EventType type : {SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP}) {
        SDL_Event event;
        SDL_zero(event);
        event.type = type;
        event.key.type = type;
        event.key.down = type == SDL_EVENT_KEY_DOWN;
        event.key.key = SDLK_RETURN;
        event.key.scancode = SDL_SCANCODE_RETURN;
        SDL_PushEvent(&event);
    }
}
}  // namespace

bool Application::web_chat_available() const noexcept {
    if (state_ != AppState::Playing || scorecard_.is_open() || replay_mode_ || catch_up_screen_active()) return false;
    return hud_.chat_takes_text();
}

bool Application::web_chat_can_open() const noexcept {
    if (state_ != AppState::Playing || scorecard_.is_open() || replay_mode_ || catch_up_screen_active()) return false;
    return hud_.chat_can_open();
}

void Application::set_touch_ui(bool touch_on, bool vpad_on) noexcept {
    hud_.set_touch_ui(touch_on, vpad_on);
}

LayoutRect Application::web_chat_box() const noexcept {
    const LayoutRect box = hud_.chat_box_rect();
    return box.moved(picture_.x, picture_.y);
}

std::string Application::web_text_line() const {
    return hud_.get_chat_input();
}

bool Application::web_chat_do(int what, int value) {
    if (what == 4) {
        if (!web_chat_can_open()) return false;
        hud_.open_chat_input_now(value != 0);
        return true;
    }
    if (what == 5) {
        if (state_ != AppState::Playing || replay_mode_) return false;
        hud_.close_chat_input_now();
        return true;
    }
    if (!web_chat_available()) return false;
    switch (what) {
        case 0:
            hud_.set_chat_input(std::string());
            return true;
        case 1:
            if (value < 32 || value > 126) return false;                     // (the box takes printable ASCII only)
            hud_.handle_text_input(std::string(1, static_cast<char>(value)));
            return true;
        case 2: {
            std::string line = hud_.get_chat_input();
            if (!line.empty()) line.pop_back();
            hud_.set_chat_input(line);
            return true;
        }
        case 3:                                                              // Enter: a key press through the queue, as a keyboard makes it (it is dealt with in the next frame)
            push_return_key();
            return true;
        default:
            return false;
    }
}

}  // namespace ants::app

#if defined(__EMSCRIPTEN__)
extern ants::app::Application* g_web_app;

// For the page (web/shell.html, ANTS_CHAT): what the text boxes are now. 0: 1 while a box takes text (ants::app::Application::web_chat_available), else 0; 1 - 4: the chat box's x, y, width and
// height in the canvas's pixels (where a tap opens the keyboard); 5: the length of the line that the keyboard edits (the game's chat line); 6: 1 while mobile chat can be opened
// (ants::app::Application::web_chat_can_open), else 0; 100 + i: the code of the line's character i (-1 past the end). Anything else, or no game: -1.
extern "C" EMSCRIPTEN_KEEPALIVE int ants_chat_probe(int what) {
    if (g_web_app == nullptr) return -1;
    if (what == 0) return g_web_app->web_chat_available() ? 1 : 0;
    if (what == 6) return g_web_app->web_chat_can_open() ? 1 : 0;
    if (what >= 1 && what <= 4) {
        const ants::app::LayoutRect box = g_web_app->web_chat_box();
        return what == 1 ? box.x : what == 2 ? box.y : what == 3 ? box.w : box.h;
    }
    const std::string line = g_web_app->web_text_line();
    if (what == 5) return static_cast<int>(line.size());
    if (what >= 100 && static_cast<size_t>(what - 100) < line.size()) return static_cast<unsigned char>(line[static_cast<size_t>(what - 100)]);
    return -1;
}

// ... and what the page types: Application::web_chat_do (0 clear, 1 add a character, 2 Backspace, 3 Enter, 4 open 3D chat input, 5 close 3D chat input). 1 when the game took it, 0 when it did not, -1 for no game.
extern "C" EMSCRIPTEN_KEEPALIVE int ants_chat_do(int what, int value) {
    if (g_web_app == nullptr) return -1;
    return g_web_app->web_chat_do(what, value) ? 1 : 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE void ants_set_touch_ui(int touch_on, int vpad_on) {
    if (g_web_app != nullptr) g_web_app->set_touch_ui(touch_on != 0, vpad_on != 0);
}

extern "C" EMSCRIPTEN_KEEPALIVE int ants_touch_tool_probe() {
    return g_web_app != nullptr ? g_web_app->touch_tool_probe() : -1;
}

extern "C" EMSCRIPTEN_KEEPALIVE int ants_touch_tool_set(int tool, int locked) {
    return g_web_app != nullptr ? g_web_app->touch_tool_set(tool, locked != 0) : -1;
}
#endif
