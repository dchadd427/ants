#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ants::app {

/// Controls which physical gamepads/controllers (if any) the engine opens and polls.
/// Defaults to KeyboardMouse so flight sticks, HOTAS, throttles, pedals, and racing wheels never interfere.
enum class InputDeviceMode : uint8_t {
    KeyboardMouse = 0,
    Auto = 1,
    SpecificDevice = 2,
};

/// Button prompt icon / glyph family shown in controller hints.
enum class GamepadGlyphStyle : uint8_t {
    Auto = 0,
    Xbox = 1,
    PlayStation = 2,
    Nintendo = 3,
};

/// Human-readable button labels for the resolved controller glyph family.
struct GamepadPrompts {
    const char* family_name;
    const char* confirm;
    const char* cancel;
    const char* special;
    const char* stop;
    const char* select_drag;
    const char* order;
    const char* prev_ant;
    const char* next_ant;
    const char* ping_wheel;
    const char* pause;
    const char* tab_prev;
    const char* tab_next;
};

/// Persistent controller preferences stored in settings.ini and synced across Desktop/Web/Electron.
struct GamepadSettings {
    static constexpr int32_t kMinDeadzone = 5;
    static constexpr int32_t kMaxDeadzone = 45;
    static constexpr int32_t kDefaultDeadzone = 15;
    static constexpr int32_t kMinSensitivity = 10;
    static constexpr int32_t kMaxSensitivity = 100;
    static constexpr int32_t kDefaultSensitivity = 50;

    static constexpr size_t kMaxDeviceNameLen = 128u;

    InputDeviceMode input_mode{InputDeviceMode::KeyboardMouse};
    std::string preferred_device{};
    int32_t deadzone{kDefaultDeadzone};
    int32_t sensitivity{kDefaultSensitivity};
    GamepadGlyphStyle glyphs{GamepadGlyphStyle::Auto};

    float deadzone_norm() const noexcept;
    float sensitivity_scale() const noexcept;

    bool operator==(const GamepadSettings& o) const noexcept {
        return input_mode == o.input_mode && preferred_device == o.preferred_device &&
               deadzone == o.deadzone && sensitivity == o.sensitivity && glyphs == o.glyphs;
    }
    bool operator!=(const GamepadSettings& o) const noexcept { return !(*this == o); }
};

/// Parses an input_device setting ("kbm", "auto", or "device:<name>"). Returns false on invalid input.
bool parse_input_device(const std::string& text, InputDeviceMode& mode_out, std::string& device_out);

/// Formats canonical input_device setting ("kbm", "auto", or "device:<name>").
std::string format_input_device(InputDeviceMode mode, const std::string& device);

/// Returns true if a device name clearly identifies a non-gamepad peripheral
/// (flight stick, HOTAS, throttle, rudder pedals, yoke, racing wheel, shifter, 3D mouse, vJoy, etc.).
bool is_non_gamepad_peripheral(const std::string& device_name) noexcept;

/// Pure device-selection gate: decides whether a physical SDL device may be opened under `settings`.
/// - KeyboardMouse: always returns false (ignores all physical controllers/sticks).
/// - Auto: requires standard SDL GameController mapping and rejects non-gamepad peripherals.
/// - SpecificDevice: accepts only the exact preferred_device name (requires SDL GameController support).
bool input_device_accepts(const GamepadSettings& settings,
                          bool is_game_controller,
                          const std::string& device_name) noexcept;

/// Detects the most likely glyph family from an SDL or Browser Gamepad device name.
GamepadGlyphStyle detect_glyph_style(const std::string& controller_name) noexcept;

/// Resolves Auto against controller_name; explicit styles pass through unchanged.
GamepadGlyphStyle resolve_glyph_style(GamepadGlyphStyle setting, const std::string& controller_name) noexcept;

/// Parses "auto", "xbox", "playstation" ("ps"), "nintendo" ("switch"), or "0".."3" (case-insensitive).
bool parse_glyph_style(const std::string& text, GamepadGlyphStyle& out) noexcept;

/// Canonical settings word ("auto", "xbox", "playstation", "nintendo").
const char* glyph_style_word(GamepadGlyphStyle style) noexcept;

/// Returns prompt text labels for a concrete (non-Auto) glyph style. Auto falls back to Xbox.
const GamepadPrompts& prompts_for_glyph_style(GamepadGlyphStyle style) noexcept;

/// 2D analog stick vector in [-1, 1]^2.
struct Stick2D {
    float x{0.0f};
    float y{0.0f};
};

/// Applies scaled radial deadzone and hybrid linear/quadratic precision response curve.
Stick2D apply_radial_deadzone(float raw_x, float raw_y, float deadzone) noexcept;

/// Standard 14-button gamepad layout matching SDL_GameControllerButton & W3C Standard Gamepad.
enum class GamepadButton : uint8_t {
    South = 0,          // Xbox A / PS Cross / Nintendo B
    East = 1,           // Xbox B / PS Circle / Nintendo A
    West = 2,           // Xbox X / PS Square / Nintendo Y
    North = 3,          // Xbox Y / PS Triangle / Nintendo X
    Back = 4,           // View / Share / Minus
    Start = 5,          // Menu / Options / Plus
    LeftStick = 6,      // L3 / LS
    RightStick = 7,     // R3 / RS
    LeftShoulder = 8,   // LB / L1 / L
    RightShoulder = 9,  // RB / R1 / R
    DpadUp = 10,
    DpadDown = 11,
    DpadLeft = 12,
    DpadRight = 13,
};

inline constexpr uint32_t gamepad_button_bit(GamepadButton b) noexcept {
    return uint32_t{1u} << static_cast<uint32_t>(b);
}

/// Snapshot of current normalized controller axes and buttons for one frame.
struct GamepadInputSnapshot {
    float left_x{0.0f};       // -1 (left) .. +1 (right)
    float left_y{0.0f};       // -1 (up)   .. +1 (down)
    float right_x{0.0f};      // -1 (left) .. +1 (right)
    float right_y{0.0f};      // -1 (up)   .. +1 (down)
    float left_trigger{0.0f}; //  0 .. +1
    float right_trigger{0.0f};//  0 .. +1
    uint32_t buttons{0u};     // bitmask of gamepad_button_bit(...)

    bool down(GamepadButton b) const noexcept { return (buttons & gamepad_button_bit(b)) != 0u; }
    void set(GamepadButton b, bool pressed) noexcept {
        if (pressed) buttons |= gamepad_button_bit(b);
        else buttons &= ~gamepad_button_bit(b);
    }
};

enum class GamepadActionKind : uint8_t {
    CameraPan,
    CursorMove,
    LeftDown,
    LeftUp,
    RightDown,
    RightUp,
    SpecialAbility,
    StopSelected,
    SelectAll,
    HomeHill,
    PrevAnt,
    NextAnt,
    ZoomIn,
    ZoomOut,
    PingWheelBegin,
    PingWheelUpdate,
    PingWheelFinish,
    PingWheelCancel,
    CancelOrBack,
    Confirm,
    TogglePauseMenu,
    MenuUp,
    MenuDown,
    MenuLeft,
    MenuRight,
    MenuTabPrev,
    MenuTabNext,
};

struct GamepadAction {
    GamepadActionKind kind{GamepadActionKind::CursorMove};
    int32_t x{0};
    int32_t y{0};
    float dx{0.0f};
    float dy{0.0f};
};

/// Pure, SDL-free controller input state machine for both RTS gameplay and UI/menu navigation.
class GamepadModel {
public:
    static constexpr float kTriggerPressThreshold = 0.35f;
    static constexpr float kTriggerReleaseThreshold = 0.20f;
    static constexpr float kMenuAxisThreshold = 0.45f;
    static constexpr float kMenuRepeatDelaySec = 0.34f;
    static constexpr float kMenuRepeatIntervalSec = 0.11f;
    static constexpr float kBasePanSpeedPxPerSec = 640.0f;
    static constexpr float kBaseCursorSpeedPxPerSec = 540.0f;
    static constexpr float kPingWheelRadiusPx = 68.0f;
    static constexpr float kRestingAxisWakeDelta = 0.25f;

    void set_settings(const GamepadSettings& settings);
    const GamepadSettings& settings() const noexcept { return settings_; }

    /// Marks the controller connected or disconnected.
    /// When `arm_resting_axis_guard` is true (used for physical controllers in Auto mode),
    /// any axis that is already deflected on connect with no buttons held (e.g. a parked throttle
    /// or stuck stick) is ignored until a button is pressed or an axis moves >= kRestingAxisWakeDelta
    /// away from its initial resting sample.
    void set_connected(bool connected, const std::string& name = "", bool arm_resting_axis_guard = false);
    bool connected() const noexcept { return connected_; }
    bool resting_axis_guard_active() const noexcept { return resting_guard_armed_; }
    const std::string& controller_name() const noexcept { return controller_name_; }

    /// Picture bounds in logical pixels (used to clamp the virtual cursor).
    void set_picture_size(int32_t w, int32_t h) noexcept;

    /// Synchronizes the virtual cursor to the current pointer location when switching from mouse to gamepad.
    void sync_cursor(int32_t x, int32_t y) noexcept;

    /// Marks mouse/touch/keyboard as active so the gamepad virtual cursor & prompt bar auto-hide.
    void on_other_input() noexcept { active_ = false; }
    bool active() const noexcept { return connected_ && active_; }

    int32_t cursor_x() const noexcept;
    int32_t cursor_y() const noexcept;
    bool left_held() const noexcept { return left_held_; }
    bool right_held() const noexcept { return right_held_; }
    bool ping_held() const noexcept { return ping_held_; }

    GamepadGlyphStyle effective_glyph_style() const noexcept {
        return resolve_glyph_style(settings_.glyphs, controller_name_);
    }
    const GamepadPrompts& prompts() const noexcept {
        return prompts_for_glyph_style(effective_glyph_style());
    }

    /// Releases any held clicks/drags cleanly (e.g. on focus loss or controller disconnect).
    std::vector<GamepadAction> reset_holds();

    /// Advances one frame and returns ordered engine/UI actions.
    std::vector<GamepadAction> update(const GamepadInputSnapshot& snap,
                                      float dt_sec,
                                      bool in_match,
                                      bool modal_or_menu,
                                      bool ping_wheel_active);

private:
    enum class NavDir : uint8_t { None = 0, Up, Down, Left, Right };

    void clamp_cursor() noexcept;
    static NavDir nav_direction(const GamepadInputSnapshot& snap, const Stick2D& left_stick) noexcept;
    static GamepadActionKind action_for_nav(NavDir dir) noexcept;

    GamepadSettings settings_{};
    bool connected_{false};
    bool active_{false};
    std::string controller_name_{};

    int32_t pic_w_{1280};
    int32_t pic_h_{720};
    float cursor_x_{640.0f};
    float cursor_y_{360.0f};

    uint32_t prev_buttons_{0u};
    bool rt_pressed_{false};
    bool lt_pressed_{false};
    bool left_held_{false};
    bool right_held_{false};
    bool ping_held_{false};
    int32_t ping_anchor_x_{0};
    int32_t ping_anchor_y_{0};

    NavDir nav_dir_{NavDir::None};
    float nav_timer_{0.0f};
    bool nav_repeating_{false};

    bool resting_guard_armed_{false};
    bool resting_baseline_captured_{false};
    GamepadInputSnapshot resting_baseline_{};
};

}  // namespace ants::app
