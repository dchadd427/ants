// Pure, SDL-free gamepad/controller input state machine (include/ants_app/gamepad.hpp).
#include "ants_app/gamepad.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ants::app {

namespace {

std::string to_lower_ascii(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool contains_ci(const std::string& lower_haystack, const char* needle) noexcept {
    return lower_haystack.find(needle) != std::string::npos;
}

std::string trim_ascii(const std::string& text) {
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0) ++start;
    size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) --end;
    return text.substr(start, end - start);
}

std::string sanitize_device_name(const std::string& raw) {
    const std::string trimmed = trim_ascii(raw);
    std::string out;
    out.reserve(std::min(trimmed.size(), GamepadSettings::kMaxDeviceNameLen));
    for (char c : trimmed) {
        const unsigned char uc = static_cast<unsigned char>(c);
        if (uc >= 0x20u && uc <= 0x7Eu) {
            out.push_back(c);
            if (out.size() >= GamepadSettings::kMaxDeviceNameLen) break;
        }
    }
    return trim_ascii(out);
}

constexpr const char* kNonGamepadKeywords[] = {
    // Flight sticks, HOTAS, throttles, yokes, rudder pedals
    "hotas",
    "throttle",
    "rudder",
    "pedal",
    "yoke",
    "flight",
    "joystick",
    "warthog",
    "t.16000",
    "t16000",
    "t.flight",
    "twcs",
    "saitek",
    "virpil",
    "vpc ",
    "vkb",
    "gladiator",
    "gunfighter",
    "winwing",
    "extreme 3d",
    "sidewinder",
    "fighterstick",
    "combatstick",
    "ch products",
    "honeycomb",
    "crosswind",
    " x52",
    " x55",
    " x56",
    "x-52",
    "x-55",
    "x-56",
    // Racing wheels, shifters, handbrakes
    "wheel",
    "steering",
    "racing",
    "shifter",
    "handbrake",
    "fanatec",
    "moza",
    "simucube",
    "simagic",
    "driving force",
    "logitech g25",
    "logitech g27",
    "logitech g29",
    "logitech g920",
    "logitech g923",
    "csl dd",
    "dd pro",
    // 3D mice, virtual joystick drivers, macro pads, instruments
    "spacemouse",
    "space mouse",
    "3dconnexion",
    "spacenavigator",
    "vjoy",
    "trackir",
    "headtrack",
    "stream deck",
    "tartarus",
    "orbweaver",
    "azeron",
    "guitar",
    "drum",
    "dance pad",
};

constexpr GamepadPrompts kXboxPrompts{
    "Xbox", "A", "B", "Y", "X", "RT", "LT", "LB", "RB", "RS", "Menu", "LB", "RB",
};

constexpr GamepadPrompts kPlayStationPrompts{
    "PlayStation", "Cross", "Circle", "Triangle", "Square", "R2", "L2", "L1", "R1", "R3", "Options", "L1", "R1",
};

constexpr GamepadPrompts kNintendoPrompts{
    "Nintendo", "B", "A", "X", "Y", "ZR", "ZL", "L", "R", "RS", "+", "L", "R",
};

}  // namespace

float GamepadSettings::deadzone_norm() const noexcept {
    const int32_t dz = std::clamp(deadzone, kMinDeadzone, kMaxDeadzone);
    return static_cast<float>(dz) / 100.0f;
}

float GamepadSettings::sensitivity_scale() const noexcept {
    const int32_t s = std::clamp(sensitivity, kMinSensitivity, kMaxSensitivity);
    const float t = static_cast<float>(s - kMinSensitivity) /
                    static_cast<float>(kMaxSensitivity - kMinSensitivity);
    return 0.35f + 1.65f * t;
}

bool parse_input_device(const std::string& text, InputDeviceMode& mode_out, std::string& device_out) {
    const std::string trimmed = trim_ascii(text);
    if (trimmed.empty()) return false;
    const std::string lower = to_lower_ascii(trimmed);
    if (lower == "kbm" || lower == "keyboard" || lower == "keyboard_mouse" ||
        lower == "none" || lower == "off" || lower == "0") {
        mode_out = InputDeviceMode::KeyboardMouse;
        device_out.clear();
        return true;
    }
    if (lower == "auto" || lower == "controller" || lower == "gamepad" || lower == "1") {
        mode_out = InputDeviceMode::Auto;
        device_out.clear();
        return true;
    }
    if (lower.rfind("device:", 0) == 0) {
        const std::string raw_name = trimmed.substr(7);
        for (char c : raw_name) {
            const unsigned char uc = static_cast<unsigned char>(c);
            if (uc < 0x20u || uc > 0x7Eu) return false;
        }
        const std::string clean_name = trim_ascii(raw_name);
        if (clean_name.empty() || clean_name.size() > GamepadSettings::kMaxDeviceNameLen) return false;
        mode_out = InputDeviceMode::SpecificDevice;
        device_out = clean_name;
        return true;
    }
    return false;
}

std::string format_input_device(InputDeviceMode mode, const std::string& device) {
    if (mode == InputDeviceMode::Auto) return "auto";
    if (mode == InputDeviceMode::SpecificDevice) {
        const std::string clean = sanitize_device_name(device);
        if (!clean.empty()) return "device:" + clean;
    }
    return "kbm";
}

bool is_non_gamepad_peripheral(const std::string& device_name) noexcept {
    if (device_name.empty()) return false;
    const std::string lower = to_lower_ascii(device_name);
    for (const char* kw : kNonGamepadKeywords) {
        if (contains_ci(lower, kw)) return true;
    }
    return false;
}

bool input_device_accepts(const GamepadSettings& settings,
                          bool is_game_controller,
                          const std::string& device_name) noexcept {
    if (settings.input_mode == InputDeviceMode::KeyboardMouse) return false;
    if (!is_game_controller) return false;
    if (settings.input_mode == InputDeviceMode::Auto) {
        return !is_non_gamepad_peripheral(device_name);
    }
    if (settings.input_mode == InputDeviceMode::SpecificDevice) {
        return !settings.preferred_device.empty() && device_name == settings.preferred_device;
    }
    return false;
}

GamepadGlyphStyle detect_glyph_style(const std::string& controller_name) noexcept {
    if (controller_name.empty()) return GamepadGlyphStyle::Xbox;
    const std::string lower = to_lower_ascii(controller_name);
    if (contains_ci(lower, "xbox") || contains_ci(lower, "xinput") || contains_ci(lower, "microsoft")) {
        return GamepadGlyphStyle::Xbox;
    }
    if (contains_ci(lower, "playstation") || contains_ci(lower, "dualsense") ||
        contains_ci(lower, "dualshock") || contains_ci(lower, "sony") ||
        contains_ci(lower, "ps5") || contains_ci(lower, "ps4") || contains_ci(lower, "ps3") ||
        contains_ci(lower, "wireless controller")) {
        return GamepadGlyphStyle::PlayStation;
    }
    if (contains_ci(lower, "nintendo") || contains_ci(lower, "switch") ||
        contains_ci(lower, "joy-con") || contains_ci(lower, "joycon") ||
        contains_ci(lower, "pro controller")) {
        return GamepadGlyphStyle::Nintendo;
    }
    return GamepadGlyphStyle::Xbox;
}

GamepadGlyphStyle resolve_glyph_style(GamepadGlyphStyle setting, const std::string& controller_name) noexcept {
    if (setting != GamepadGlyphStyle::Auto) return setting;
    return detect_glyph_style(controller_name);
}

bool parse_glyph_style(const std::string& text, GamepadGlyphStyle& out) noexcept {
    const std::string lower = to_lower_ascii(text);
    size_t start = 0;
    while (start < lower.size() && std::isspace(static_cast<unsigned char>(lower[start])) != 0) ++start;
    size_t end = lower.size();
    while (end > start && std::isspace(static_cast<unsigned char>(lower[end - 1])) != 0) --end;
    const std::string norm = lower.substr(start, end - start);
    if (norm == "auto" || norm == "0") { out = GamepadGlyphStyle::Auto; return true; }
    if (norm == "xbox" || norm == "1") { out = GamepadGlyphStyle::Xbox; return true; }
    if (norm == "playstation" || norm == "ps" || norm == "ps4" || norm == "ps5" || norm == "2") {
        out = GamepadGlyphStyle::PlayStation;
        return true;
    }
    if (norm == "nintendo" || norm == "switch" || norm == "3") {
        out = GamepadGlyphStyle::Nintendo;
        return true;
    }
    return false;
}

const char* glyph_style_word(GamepadGlyphStyle style) noexcept {
    switch (style) {
        case GamepadGlyphStyle::Auto:        return "auto";
        case GamepadGlyphStyle::Xbox:        return "xbox";
        case GamepadGlyphStyle::PlayStation: return "playstation";
        case GamepadGlyphStyle::Nintendo:    return "nintendo";
    }
    return "auto";
}

const GamepadPrompts& prompts_for_glyph_style(GamepadGlyphStyle style) noexcept {
    switch (style) {
        case GamepadGlyphStyle::PlayStation: return kPlayStationPrompts;
        case GamepadGlyphStyle::Nintendo:    return kNintendoPrompts;
        case GamepadGlyphStyle::Auto:
        case GamepadGlyphStyle::Xbox:
        default:                             return kXboxPrompts;
    }
}

Stick2D apply_radial_deadzone(float raw_x, float raw_y, float deadzone) noexcept {
    if (!std::isfinite(raw_x) || !std::isfinite(raw_y)) return Stick2D{0.0f, 0.0f};
    const float dz = std::clamp(deadzone, 0.01f, 0.85f);
    const float rx = std::clamp(raw_x, -1.0f, 1.0f);
    const float ry = std::clamp(raw_y, -1.0f, 1.0f);
    const float mag = std::hypot(rx, ry);
    if (mag <= dz || mag <= 1.0e-6f) return Stick2D{0.0f, 0.0f};
    const float rescaled = std::clamp((mag - dz) / (1.0f - dz), 0.0f, 1.0f);
    const float curved = 0.55f * rescaled + 0.45f * rescaled * rescaled;
    const float scale = curved / mag;
    return Stick2D{rx * scale, ry * scale};
}

void GamepadModel::set_settings(const GamepadSettings& settings) {
    settings_.input_mode = settings.input_mode;
    settings_.preferred_device = settings.preferred_device;
    settings_.deadzone = std::clamp(settings.deadzone, GamepadSettings::kMinDeadzone, GamepadSettings::kMaxDeadzone);
    settings_.sensitivity = std::clamp(settings.sensitivity, GamepadSettings::kMinSensitivity, GamepadSettings::kMaxSensitivity);
    settings_.glyphs = settings.glyphs;
}

void GamepadModel::set_connected(bool connected, const std::string& name, bool arm_resting_axis_guard) {
    connected_ = connected;
    active_ = false;
    prev_buttons_ = 0u;
    rt_pressed_ = false;
    lt_pressed_ = false;
    left_held_ = false;
    right_held_ = false;
    ping_held_ = false;
    nav_dir_ = NavDir::None;
    nav_timer_ = 0.0f;
    nav_repeating_ = false;
    resting_baseline_captured_ = false;
    resting_baseline_ = GamepadInputSnapshot{};
    if (connected) {
        controller_name_ = name;
        resting_guard_armed_ = arm_resting_axis_guard;
    } else {
        controller_name_.clear();
        resting_guard_armed_ = false;
    }
}

void GamepadModel::set_picture_size(int32_t w, int32_t h) noexcept {
    if (w > 0 && h > 0) {
        pic_w_ = w;
        pic_h_ = h;
        clamp_cursor();
    }
}

void GamepadModel::sync_cursor(int32_t x, int32_t y) noexcept {
    cursor_x_ = static_cast<float>(x);
    cursor_y_ = static_cast<float>(y);
    clamp_cursor();
}

int32_t GamepadModel::cursor_x() const noexcept {
    return std::clamp(static_cast<int32_t>(std::lround(cursor_x_)), 0, std::max(0, pic_w_ - 1));
}

int32_t GamepadModel::cursor_y() const noexcept {
    return std::clamp(static_cast<int32_t>(std::lround(cursor_y_)), 0, std::max(0, pic_h_ - 1));
}

void GamepadModel::clamp_cursor() noexcept {
    const float max_x = static_cast<float>(std::max(0, pic_w_ - 1));
    const float max_y = static_cast<float>(std::max(0, pic_h_ - 1));
    cursor_x_ = std::clamp(cursor_x_, 0.0f, max_x);
    cursor_y_ = std::clamp(cursor_y_, 0.0f, max_y);
}

GamepadModel::NavDir GamepadModel::nav_direction(const GamepadInputSnapshot& snap, const Stick2D& left_stick) noexcept {
    if (snap.down(GamepadButton::DpadUp)) return NavDir::Up;
    if (snap.down(GamepadButton::DpadDown)) return NavDir::Down;
    if (snap.down(GamepadButton::DpadLeft)) return NavDir::Left;
    if (snap.down(GamepadButton::DpadRight)) return NavDir::Right;
    const float ax = std::fabs(left_stick.x);
    const float ay = std::fabs(left_stick.y);
    if (ax < kMenuAxisThreshold && ay < kMenuAxisThreshold) return NavDir::None;
    if (ay >= ax) return left_stick.y < 0.0f ? NavDir::Up : NavDir::Down;
    return left_stick.x < 0.0f ? NavDir::Left : NavDir::Right;
}

GamepadActionKind GamepadModel::action_for_nav(NavDir dir) noexcept {
    switch (dir) {
        case NavDir::Up:    return GamepadActionKind::MenuUp;
        case NavDir::Down:  return GamepadActionKind::MenuDown;
        case NavDir::Left:  return GamepadActionKind::MenuLeft;
        case NavDir::Right: return GamepadActionKind::MenuRight;
        case NavDir::None:
        default:            return GamepadActionKind::MenuDown;
    }
}

std::vector<GamepadAction> GamepadModel::reset_holds() {
    std::vector<GamepadAction> out;
    const int32_t cx = cursor_x();
    const int32_t cy = cursor_y();
    if (left_held_) {
        out.push_back(GamepadAction{GamepadActionKind::LeftUp, cx, cy, 0.0f, 0.0f});
        left_held_ = false;
    }
    if (right_held_) {
        out.push_back(GamepadAction{GamepadActionKind::RightUp, cx, cy, 0.0f, 0.0f});
        right_held_ = false;
    }
    if (ping_held_) {
        out.push_back(GamepadAction{GamepadActionKind::PingWheelCancel, cx, cy, 0.0f, 0.0f});
        ping_held_ = false;
    }
    nav_dir_ = NavDir::None;
    nav_timer_ = 0.0f;
    nav_repeating_ = false;
    return out;
}

std::vector<GamepadAction> GamepadModel::update(const GamepadInputSnapshot& snap,
                                                float dt_sec,
                                                bool in_match,
                                                bool modal_or_menu,
                                                bool ping_wheel_active) {
    std::vector<GamepadAction> out;
    if (!connected_) return out;

    const float dt = std::clamp(std::isfinite(dt_sec) ? dt_sec : 0.0f, 0.0f, 0.10f);
    const float dz = settings_.deadzone_norm();
    const float sens = settings_.sensitivity_scale();

    const Stick2D left_stick = apply_radial_deadzone(snap.left_x, snap.left_y, dz);
    const Stick2D right_stick = apply_radial_deadzone(snap.right_x, snap.right_y, dz);

    // Resting-axis drift guard (active for physical controllers opened in Auto mode):
    // If an axis is already deflected on initial connect with zero buttons pressed (e.g. a parked
    // throttle or stuck stick), ignore static axis readings until a button is pressed or an axis
    // moves at least kRestingAxisWakeDelta away from its initial resting sample.
    if (resting_guard_armed_) {
        if (snap.buttons != 0u) {
            resting_guard_armed_ = false;
        } else if (!resting_baseline_captured_) {
            resting_baseline_ = snap;
            resting_baseline_captured_ = true;
            const bool deflected_at_rest =
                left_stick.x != 0.0f || left_stick.y != 0.0f ||
                right_stick.x != 0.0f || right_stick.y != 0.0f ||
                snap.left_trigger >= kTriggerPressThreshold ||
                snap.right_trigger >= kTriggerPressThreshold;
            if (!deflected_at_rest) {
                resting_guard_armed_ = false;
            } else {
                return out;
            }
        } else {
            const float d_lx = std::fabs(snap.left_x - resting_baseline_.left_x);
            const float d_ly = std::fabs(snap.left_y - resting_baseline_.left_y);
            const float d_rx = std::fabs(snap.right_x - resting_baseline_.right_x);
            const float d_ry = std::fabs(snap.right_y - resting_baseline_.right_y);
            const float d_lt = std::fabs(snap.left_trigger - resting_baseline_.left_trigger);
            const float d_rt = std::fabs(snap.right_trigger - resting_baseline_.right_trigger);
            const float max_delta = std::max({d_lx, d_ly, d_rx, d_ry, d_lt, d_rt});
            if (max_delta >= kRestingAxisWakeDelta) {
                resting_guard_armed_ = false;
            } else {
                return out;
            }
        }
    }

    const bool next_rt = rt_pressed_ ? (snap.right_trigger > kTriggerReleaseThreshold)
                                     : (snap.right_trigger >= kTriggerPressThreshold);
    const bool next_lt = lt_pressed_ ? (snap.left_trigger > kTriggerReleaseThreshold)
                                     : (snap.left_trigger >= kTriggerPressThreshold);
    const bool rt_edge_down = next_rt && !rt_pressed_;
    const bool rt_edge_up = !next_rt && rt_pressed_;
    const bool lt_edge_down = next_lt && !lt_pressed_;
    const bool lt_edge_up = !next_lt && lt_pressed_;
    rt_pressed_ = next_rt;
    lt_pressed_ = next_lt;

    const uint32_t newly_pressed = snap.buttons & ~prev_buttons_;
    const uint32_t newly_released = prev_buttons_ & ~snap.buttons;
    prev_buttons_ = snap.buttons;

    const auto just_pressed = [newly_pressed](GamepadButton b) noexcept {
        return (newly_pressed & gamepad_button_bit(b)) != 0u;
    };
    const auto just_released = [newly_released](GamepadButton b) noexcept {
        return (newly_released & gamepad_button_bit(b)) != 0u;
    };

    const bool any_input = (left_stick.x != 0.0f || left_stick.y != 0.0f ||
                            right_stick.x != 0.0f || right_stick.y != 0.0f ||
                            next_rt || next_lt || snap.buttons != 0u);
    if (any_input) active_ = true;

    // Start toggles pause / settings menu from either gameplay or menus.
    if (just_pressed(GamepadButton::Start)) {
        out.push_back(GamepadAction{GamepadActionKind::TogglePauseMenu, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }

    const bool menu_mode = !in_match || modal_or_menu;
    if (menu_mode) {
        // Release any active gameplay drags/ping wheel when entering a menu or modal.
        if (ping_held_) {
            out.push_back(GamepadAction{GamepadActionKind::PingWheelCancel, cursor_x(), cursor_y(), 0.0f, 0.0f});
            ping_held_ = false;
        }
        if (right_held_) {
            out.push_back(GamepadAction{GamepadActionKind::RightUp, cursor_x(), cursor_y(), 0.0f, 0.0f});
            right_held_ = false;
        }

        // Right stick still moves the virtual cursor smoothly over any menu screen.
        if (right_stick.x != 0.0f || right_stick.y != 0.0f) {
            const int32_t before_x = cursor_x();
            const int32_t before_y = cursor_y();
            cursor_x_ += right_stick.x * kBaseCursorSpeedPxPerSec * sens * dt;
            cursor_y_ += right_stick.y * kBaseCursorSpeedPxPerSec * sens * dt;
            clamp_cursor();
            if (cursor_x() != before_x || cursor_y() != before_y) {
                out.push_back(GamepadAction{GamepadActionKind::CursorMove, cursor_x(), cursor_y(), 0.0f, 0.0f});
            }
        }

        // RT lets players click directly at the virtual cursor on complex 3D lobby/map screens.
        if (rt_edge_down && !left_held_) {
            out.push_back(GamepadAction{GamepadActionKind::CursorMove, cursor_x(), cursor_y(), 0.0f, 0.0f});
            out.push_back(GamepadAction{GamepadActionKind::LeftDown, cursor_x(), cursor_y(), 0.0f, 0.0f});
            left_held_ = true;
        } else if (rt_edge_up && left_held_) {
            out.push_back(GamepadAction{GamepadActionKind::LeftUp, cursor_x(), cursor_y(), 0.0f, 0.0f});
            left_held_ = false;
        }

        // D-pad / Left stick directional navigation with hold-repeat.
        const NavDir dir = nav_direction(snap, left_stick);
        if (dir == NavDir::None) {
            nav_dir_ = NavDir::None;
            nav_timer_ = 0.0f;
            nav_repeating_ = false;
        } else if (dir != nav_dir_) {
            nav_dir_ = dir;
            nav_timer_ = 0.0f;
            nav_repeating_ = false;
            out.push_back(GamepadAction{action_for_nav(dir), cursor_x(), cursor_y(), 0.0f, 0.0f});
        } else {
            nav_timer_ += dt;
            const float limit = nav_repeating_ ? kMenuRepeatIntervalSec : kMenuRepeatDelaySec;
            if (nav_timer_ >= limit) {
                nav_timer_ -= limit;
                nav_repeating_ = true;
                out.push_back(GamepadAction{action_for_nav(dir), cursor_x(), cursor_y(), 0.0f, 0.0f});
            }
        }

        if (just_pressed(GamepadButton::LeftShoulder)) {
            out.push_back(GamepadAction{GamepadActionKind::MenuTabPrev, cursor_x(), cursor_y(), 0.0f, 0.0f});
        }
        if (just_pressed(GamepadButton::RightShoulder)) {
            out.push_back(GamepadAction{GamepadActionKind::MenuTabNext, cursor_x(), cursor_y(), 0.0f, 0.0f});
        }
        if (just_pressed(GamepadButton::South)) {
            out.push_back(GamepadAction{GamepadActionKind::Confirm, cursor_x(), cursor_y(), 0.0f, 0.0f});
        }
        if (just_pressed(GamepadButton::East)) {
            out.push_back(GamepadAction{GamepadActionKind::CancelOrBack, cursor_x(), cursor_y(), 0.0f, 0.0f});
        }
        return out;
    }

    // ---- In-Match Gameplay Mode ----
    nav_dir_ = NavDir::None;
    nav_timer_ = 0.0f;
    nav_repeating_ = false;

    // 1. Right Stick -> smooth camera panning.
    if (right_stick.x != 0.0f || right_stick.y != 0.0f) {
        const float dx = right_stick.x * kBasePanSpeedPxPerSec * sens * dt;
        const float dy = right_stick.y * kBasePanSpeedPxPerSec * sens * dt;
        if (std::fabs(dx) > 1.0e-4f || std::fabs(dy) > 1.0e-4f) {
            out.push_back(GamepadAction{GamepadActionKind::CameraPan, 0, 0, dx, dy});
        }
    }

    // 2. Tactical Ping Wheel (RS click or Back/View held; Left Stick aims the 5-way radial sectors).
    const bool ping_pressed = just_pressed(GamepadButton::RightStick) || just_pressed(GamepadButton::Back);
    const bool ping_released = just_released(GamepadButton::RightStick) || just_released(GamepadButton::Back);
    const bool ping_still_down = snap.down(GamepadButton::RightStick) || snap.down(GamepadButton::Back);

    if (ping_pressed && !ping_wheel_active) {
        if (left_held_) {
            out.push_back(GamepadAction{GamepadActionKind::LeftUp, cursor_x(), cursor_y(), 0.0f, 0.0f});
            left_held_ = false;
        }
        ping_anchor_x_ = cursor_x();
        ping_anchor_y_ = cursor_y();
        ping_held_ = true;
        ping_wheel_active = true;
        out.push_back(GamepadAction{GamepadActionKind::PingWheelBegin, ping_anchor_x_, ping_anchor_y_, 0.0f, 0.0f});
    }

    if (ping_wheel_active) {
        if (just_pressed(GamepadButton::East)) {
            ping_held_ = false;
            out.push_back(GamepadAction{GamepadActionKind::PingWheelCancel, ping_anchor_x_, ping_anchor_y_, 0.0f, 0.0f});
            return out;
        }
        const int32_t aim_x = std::clamp(
            ping_anchor_x_ + static_cast<int32_t>(std::lround(left_stick.x * kPingWheelRadiusPx)),
            0, std::max(0, pic_w_ - 1));
        const int32_t aim_y = std::clamp(
            ping_anchor_y_ + static_cast<int32_t>(std::lround(left_stick.y * kPingWheelRadiusPx)),
            0, std::max(0, pic_h_ - 1));
        out.push_back(GamepadAction{GamepadActionKind::PingWheelUpdate, aim_x, aim_y, 0.0f, 0.0f});
        if ((ping_held_ && ping_released && !ping_still_down) || just_pressed(GamepadButton::South)) {
            ping_held_ = false;
            out.push_back(GamepadAction{GamepadActionKind::PingWheelFinish, aim_x, aim_y, 0.0f, 0.0f});
        }
        return out;
    }
    ping_held_ = false;

    // 3. Left Stick -> virtual cursor movement.
    if (left_stick.x != 0.0f || left_stick.y != 0.0f) {
        const int32_t before_x = cursor_x();
        const int32_t before_y = cursor_y();
        cursor_x_ += left_stick.x * kBaseCursorSpeedPxPerSec * sens * dt;
        cursor_y_ += left_stick.y * kBaseCursorSpeedPxPerSec * sens * dt;
        clamp_cursor();
        if (cursor_x() != before_x || cursor_y() != before_y) {
            out.push_back(GamepadAction{GamepadActionKind::CursorMove, cursor_x(), cursor_y(), 0.0f, 0.0f});
        }
    }

    // 4. Primary Select / Order / Hold-to-Box-Select (RT or A/South).
    const bool primary_down = next_rt || snap.down(GamepadButton::South);
    if ((rt_edge_down || just_pressed(GamepadButton::South)) && !left_held_) {
        out.push_back(GamepadAction{GamepadActionKind::CursorMove, cursor_x(), cursor_y(), 0.0f, 0.0f});
        out.push_back(GamepadAction{GamepadActionKind::LeftDown, cursor_x(), cursor_y(), 0.0f, 0.0f});
        left_held_ = true;
    } else if (left_held_ && !primary_down) {
        out.push_back(GamepadAction{GamepadActionKind::LeftUp, cursor_x(), cursor_y(), 0.0f, 0.0f});
        left_held_ = false;
    }

    // 5. Secondary Right-Click Order (LT).
    if (lt_edge_down && !right_held_) {
        out.push_back(GamepadAction{GamepadActionKind::CursorMove, cursor_x(), cursor_y(), 0.0f, 0.0f});
        out.push_back(GamepadAction{GamepadActionKind::RightDown, cursor_x(), cursor_y(), 0.0f, 0.0f});
        right_held_ = true;
    } else if (lt_edge_up && right_held_) {
        out.push_back(GamepadAction{GamepadActionKind::RightUp, cursor_x(), cursor_y(), 0.0f, 0.0f});
        right_held_ = false;
    }

    // 6. Face buttons & bumpers for RTS commands & special abilities.
    if (just_pressed(GamepadButton::North)) {
        out.push_back(GamepadAction{GamepadActionKind::SpecialAbility, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }
    if (just_pressed(GamepadButton::West)) {
        out.push_back(GamepadAction{GamepadActionKind::StopSelected, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }
    if (just_pressed(GamepadButton::East)) {
        out.push_back(GamepadAction{GamepadActionKind::CancelOrBack, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }
    if (just_pressed(GamepadButton::LeftShoulder)) {
        out.push_back(GamepadAction{GamepadActionKind::PrevAnt, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }
    if (just_pressed(GamepadButton::RightShoulder)) {
        out.push_back(GamepadAction{GamepadActionKind::NextAnt, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }

    // 7. D-Pad for quick camera zoom, Home Anthill, and Select All.
    if (just_pressed(GamepadButton::DpadUp)) {
        out.push_back(GamepadAction{GamepadActionKind::ZoomIn, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }
    if (just_pressed(GamepadButton::DpadDown)) {
        out.push_back(GamepadAction{GamepadActionKind::ZoomOut, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }
    if (just_pressed(GamepadButton::DpadLeft)) {
        out.push_back(GamepadAction{GamepadActionKind::HomeHill, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }
    if (just_pressed(GamepadButton::DpadRight)) {
        out.push_back(GamepadAction{GamepadActionKind::SelectAll, cursor_x(), cursor_y(), 0.0f, 0.0f});
    }

    return out;
}

}  // namespace ants::app
