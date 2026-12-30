// Unit and headless-Application integration tests for Gamepad/Controller support and mobile HUD non-overlap.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "ants_app/application.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/gamepad.hpp"
#include "ants_app/hud_3d.hpp"
#include "ants_test_paths.hpp"

using namespace ants;
using namespace ants::app;
namespace gm = ants::app::game_menu;

namespace {

int g_passed = 0;
int g_failed = 0;

void check(bool ok, const char* what, int line) {
    if (ok) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "FAIL (line %d): %s\n", line, what);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

bool has_action(const std::vector<GamepadAction>& actions, GamepadActionKind kind) {
    return std::any_of(actions.begin(), actions.end(), [kind](const GamepadAction& a) { return a.kind == kind; });
}

bool rects_overlap(const LayoutRect& a, const LayoutRect& b) noexcept {
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0) return false;
    return a.x < b.right() && a.right() > b.x && a.y < b.bottom() && a.bottom() > b.y;
}

void test_deadzone_and_sensitivity() {
    // Inside deadzone -> strictly zero.
    const Stick2D zero = apply_radial_deadzone(0.10f, -0.08f, 0.15f);
    CHECK(zero.x == 0.0f && zero.y == 0.0f);

    // Non-finite input -> strictly zero.
    const Stick2D nan_stick = apply_radial_deadzone(std::nanf(""), 0.5f, 0.15f);
    CHECK(nan_stick.x == 0.0f && nan_stick.y == 0.0f);

    // Full deflection -> unit magnitude along axis.
    const Stick2D full_x = apply_radial_deadzone(1.0f, 0.0f, 0.15f);
    CHECK(std::fabs(full_x.x - 1.0f) < 1e-4f && std::fabs(full_x.y) < 1e-4f);

    // Partial deflection is smooth and monotonic.
    const Stick2D mid = apply_radial_deadzone(0.55f, 0.0f, 0.15f);
    CHECK(mid.x > 0.0f && mid.x < 1.0f);
    const Stick2D higher = apply_radial_deadzone(0.80f, 0.0f, 0.15f);
    CHECK(higher.x > mid.x);

    // Diagonal normalization never exceeds unit magnitude.
    const Stick2D diag = apply_radial_deadzone(1.0f, 1.0f, 0.15f);
    CHECK(std::hypot(diag.x, diag.y) <= 1.0001f);

    // Settings clamp bounds.
    GamepadSettings s;
    s.deadzone = 1;
    CHECK(std::fabs(s.deadzone_norm() - 0.05f) < 1e-5f);
    s.deadzone = 99;
    CHECK(std::fabs(s.deadzone_norm() - 0.45f) < 1e-5f);
    s.sensitivity = 10;
    const float min_scale = s.sensitivity_scale();
    s.sensitivity = 100;
    const float max_scale = s.sensitivity_scale();
    CHECK(min_scale > 0.3f && max_scale > min_scale * 4.0f);
}

void test_glyph_detection_and_parsing() {
    CHECK(detect_glyph_style("DualSense Wireless Controller") == GamepadGlyphStyle::PlayStation);
    CHECK(detect_glyph_style("PS4 Controller") == GamepadGlyphStyle::PlayStation);
    CHECK(detect_glyph_style("Sony Interactive Entertainment Wireless Controller") == GamepadGlyphStyle::PlayStation);
    CHECK(detect_glyph_style("Nintendo Switch Pro Controller") == GamepadGlyphStyle::Nintendo);
    CHECK(detect_glyph_style("Joy-Con (L/R)") == GamepadGlyphStyle::Nintendo);
    CHECK(detect_glyph_style("Xbox Wireless Controller") == GamepadGlyphStyle::Xbox);
    CHECK(detect_glyph_style("Generic USB Gamepad") == GamepadGlyphStyle::Xbox);

    CHECK(resolve_glyph_style(GamepadGlyphStyle::Auto, "DualSense") == GamepadGlyphStyle::PlayStation);
    CHECK(resolve_glyph_style(GamepadGlyphStyle::Nintendo, "DualSense") == GamepadGlyphStyle::Nintendo);

    GamepadGlyphStyle parsed = GamepadGlyphStyle::Auto;
    CHECK(parse_glyph_style("PlayStation", parsed) && parsed == GamepadGlyphStyle::PlayStation);
    CHECK(parse_glyph_style("switch", parsed) && parsed == GamepadGlyphStyle::Nintendo);
    CHECK(parse_glyph_style("xbox", parsed) && parsed == GamepadGlyphStyle::Xbox);
    CHECK(parse_glyph_style("auto", parsed) && parsed == GamepadGlyphStyle::Auto);
    CHECK(!parse_glyph_style("invalid_family", parsed));

    CHECK(std::string(glyph_style_word(GamepadGlyphStyle::PlayStation)) == "playstation");
    CHECK(std::string(prompts_for_glyph_style(GamepadGlyphStyle::PlayStation).confirm) == "Cross");
    CHECK(std::string(prompts_for_glyph_style(GamepadGlyphStyle::Nintendo).pause) == "+");
    CHECK(std::string(prompts_for_glyph_style(GamepadGlyphStyle::Xbox).select_drag) == "RT");
}

void test_in_match_gamepad_flows() {
    GamepadModel model;
    model.set_picture_size(1280, 720);
    model.sync_cursor(640, 360);
    model.set_connected(true, "Xbox Wireless Controller");

    // 1. Only the right stick pans, even at the cursor boundary.
    GamepadInputSnapshot snap;
    snap.left_x = 0.6f;
    snap.left_y = 0.4f;
    auto acts = model.update(snap, 0.05f, true, false, false);
    CHECK(model.active());
    CHECK(!has_action(acts, GamepadActionKind::CameraPan));
    CHECK(has_action(acts, GamepadActionKind::CursorMove));
    CHECK(model.cursor_x() > 640);
    CHECK(model.cursor_y() > 360);

    model.sync_cursor(1279, 719);
    acts = model.update(snap, 0.05f, true, false, false);
    CHECK(!has_action(acts, GamepadActionKind::CameraPan));
    model.sync_cursor(640, 360);
    snap = {};
    snap.right_x = 1.0f;
    acts = model.update(snap, 0.05f, true, false, false);
    CHECK(has_action(acts, GamepadActionKind::CameraPan));
    CHECK(!has_action(acts, GamepadActionKind::CursorMove));

    // 2. Hold RT + move Left Stick -> box select drag (LeftDown -> CursorMove -> LeftUp).
    GamepadInputSnapshot drag_start;
    drag_start.right_trigger = 0.8f;
    acts = model.update(drag_start, 0.02f, true, false, false);
    CHECK(has_action(acts, GamepadActionKind::LeftDown));
    CHECK(model.left_held());

    // Hysteresis keeps RT held at 0.25 (> 0.20 release threshold) while moving left stick.
    GamepadInputSnapshot drag_move;
    drag_move.right_trigger = 0.25f;
    drag_move.left_x = 1.0f;
    acts = model.update(drag_move, 0.05f, true, false, false);
    CHECK(model.left_held());
    CHECK(!has_action(acts, GamepadActionKind::LeftUp));
    CHECK(has_action(acts, GamepadActionKind::CursorMove));

    GamepadInputSnapshot drag_end;
    drag_end.right_trigger = 0.10f;
    acts = model.update(drag_end, 0.02f, true, false, false);
    CHECK(!model.left_held());
    CHECK(has_action(acts, GamepadActionKind::LeftUp));

    // 3. LT order, Y special ability, X stop, LB/RB ant cycling, D-Pad zoom/hill/select-all.
    GamepadInputSnapshot cmd;
    cmd.left_trigger = 0.9f;
    cmd.set(GamepadButton::North, true);
    cmd.set(GamepadButton::West, true);
    cmd.set(GamepadButton::LeftShoulder, true);
    cmd.set(GamepadButton::RightShoulder, true);
    cmd.set(GamepadButton::DpadUp, true);
    cmd.set(GamepadButton::DpadLeft, true);
    cmd.set(GamepadButton::DpadRight, true);
    acts = model.update(cmd, 0.02f, true, false, false);
    CHECK(has_action(acts, GamepadActionKind::RightDown));
    CHECK(has_action(acts, GamepadActionKind::SpecialAbility));
    CHECK(has_action(acts, GamepadActionKind::StopSelected));
    CHECK(has_action(acts, GamepadActionKind::PrevAnt));
    CHECK(has_action(acts, GamepadActionKind::NextAnt));
    CHECK(has_action(acts, GamepadActionKind::ZoomIn));
    CHECK(has_action(acts, GamepadActionKind::HomeHill));
    CHECK(has_action(acts, GamepadActionKind::SelectAll));

    // Release LT cleanly.
    acts = model.update(GamepadInputSnapshot{}, 0.02f, true, false, false);
    CHECK(has_action(acts, GamepadActionKind::RightUp));

    // 4. Radial Tactical Ping Wheel (RS hold -> Left Stick steer -> release confirm).
    GamepadInputSnapshot ping_open;
    ping_open.set(GamepadButton::RightStick, true);
    acts = model.update(ping_open, 0.02f, true, false, false);
    CHECK(has_action(acts, GamepadActionKind::PingWheelBegin));
    CHECK(model.ping_held());

    GamepadInputSnapshot ping_aim;
    ping_aim.set(GamepadButton::RightStick, true);
    ping_aim.left_y = -1.0f;  // Up -> Danger sector
    acts = model.update(ping_aim, 0.02f, true, false, true);
    CHECK(has_action(acts, GamepadActionKind::PingWheelUpdate));
    for (const GamepadAction& a : acts) {
        if (a.kind == GamepadActionKind::PingWheelUpdate) {
            CHECK(a.y < model.cursor_y());
        }
    }

    acts = model.update(GamepadInputSnapshot{}, 0.02f, true, false, true);
    CHECK(has_action(acts, GamepadActionKind::PingWheelFinish));
    CHECK(!model.ping_held());

    // Ping wheel cancel via B button.
    acts = model.update(ping_open, 0.02f, true, false, false);
    CHECK(has_action(acts, GamepadActionKind::PingWheelBegin));
    GamepadInputSnapshot ping_cancel;
    ping_cancel.set(GamepadButton::RightStick, true);
    ping_cancel.set(GamepadButton::East, true);
    acts = model.update(ping_cancel, 0.02f, true, false, true);
    CHECK(has_action(acts, GamepadActionKind::PingWheelCancel));

    // Mouse/touch hides gamepad active state.
    model.on_other_input();
    CHECK(!model.active());
}

void test_menu_navigation_and_repeat() {
    GamepadModel model;
    model.set_picture_size(1280, 720);
    model.set_connected(true, "DualSense Wireless Controller");

    GamepadInputSnapshot nav;
    nav.set(GamepadButton::DpadDown, true);
    auto acts = model.update(nav, 0.02f, false, true, false);
    CHECK(has_action(acts, GamepadActionKind::MenuDown));

    // No immediate repeat before initial delay (0.34s).
    acts = model.update(nav, 0.10f, false, true, false);
    CHECK(!has_action(acts, GamepadActionKind::MenuDown));

    // After passing initial delay, repeat fires cleanly.
    acts = model.update(nav, 0.08f, false, true, false);
    acts = model.update(nav, 0.08f, false, true, false);
    acts = model.update(nav, 0.10f, false, true, false);
    CHECK(has_action(acts, GamepadActionKind::MenuDown));

    GamepadInputSnapshot tabs;
    tabs.set(GamepadButton::LeftShoulder, true);
    tabs.set(GamepadButton::RightShoulder, true);
    tabs.set(GamepadButton::South, true);
    tabs.set(GamepadButton::East, true);
    tabs.set(GamepadButton::Start, true);
    acts = model.update(tabs, 0.02f, false, true, false);
    CHECK(has_action(acts, GamepadActionKind::MenuTabPrev));
    CHECK(has_action(acts, GamepadActionKind::MenuTabNext));
    CHECK(has_action(acts, GamepadActionKind::Confirm));
    CHECK(has_action(acts, GamepadActionKind::CancelOrBack));
    CHECK(has_action(acts, GamepadActionKind::TogglePauseMenu));
}

void test_input_device_selection_and_peripheral_filter() {
    // Default GamepadSettings must be Keyboard & Mouse Only so flight sticks/HOTAS never interfere.
    GamepadSettings def;
    CHECK(def.input_mode == InputDeviceMode::KeyboardMouse);
    CHECK(def.preferred_device.empty());
    CHECK(format_input_device(def.input_mode, def.preferred_device) == "kbm");

    // Parsing & formatting roundtrip for all three modes + aliases + invalid inputs.
    InputDeviceMode mode = InputDeviceMode::Auto;
    std::string dev = "stale";
    CHECK(parse_input_device("kbm", mode, dev) && mode == InputDeviceMode::KeyboardMouse && dev.empty());
    CHECK(parse_input_device("Keyboard_Mouse", mode, dev) && mode == InputDeviceMode::KeyboardMouse && dev.empty());
    CHECK(parse_input_device("off", mode, dev) && mode == InputDeviceMode::KeyboardMouse && dev.empty());
    CHECK(parse_input_device("auto", mode, dev) && mode == InputDeviceMode::Auto && dev.empty());
    CHECK(parse_input_device("CONTROLLER", mode, dev) && mode == InputDeviceMode::Auto && dev.empty());
    CHECK(parse_input_device("device:Xbox Wireless Controller", mode, dev) &&
          mode == InputDeviceMode::SpecificDevice && dev == "Xbox Wireless Controller");
    CHECK(parse_input_device("DEVICE:  DualSense Wireless Controller  ", mode, dev) &&
          mode == InputDeviceMode::SpecificDevice && dev == "DualSense Wireless Controller");
    CHECK(!parse_input_device("", mode, dev));
    CHECK(!parse_input_device("device:", mode, dev));
    CHECK(!parse_input_device("device:   ", mode, dev));
    CHECK(!parse_input_device("device:bad\nname", mode, dev));
    CHECK(!parse_input_device("device:" + std::string(129u, 'A'), mode, dev));
    CHECK(!parse_input_device("bogus_mode", mode, dev));
    CHECK(format_input_device(InputDeviceMode::Auto, "") == "auto");
    CHECK(format_input_device(InputDeviceMode::SpecificDevice, "PS5 Pad") == "device:PS5 Pad");
    CHECK(format_input_device(InputDeviceMode::SpecificDevice, "") == "kbm");

    // Peripheral filter rejects flight sticks, HOTAS, throttles, pedals, yokes, wheels, vJoy, 3D mice.
    CHECK(is_non_gamepad_peripheral("Thrustmaster T.16000M FCS"));
    CHECK(is_non_gamepad_peripheral("Thrustmaster TWCS Throttle"));
    CHECK(is_non_gamepad_peripheral("HOTAS Warthog Joystick"));
    CHECK(is_non_gamepad_peripheral("Saitek X52 Flight Control System"));
    CHECK(is_non_gamepad_peripheral("VKB-Sim Gladiator NXT EVO"));
    CHECK(is_non_gamepad_peripheral("VPC WarBRD Rudder Pedals"));
    CHECK(is_non_gamepad_peripheral("Logitech G29 Driving Force Racing Wheel"));
    CHECK(is_non_gamepad_peripheral("Fanatec CSL DD Wheel Base"));
    CHECK(is_non_gamepad_peripheral("Honeycomb Alpha Flight Yoke"));
    CHECK(is_non_gamepad_peripheral("vJoy Device"));
    CHECK(is_non_gamepad_peripheral("3Dconnexion SpaceMouse Wireless"));

    // Standard gamepads MUST NEVER be flagged as non-gamepad peripherals.
    CHECK(!is_non_gamepad_peripheral("Xbox Wireless Controller"));
    CHECK(!is_non_gamepad_peripheral("Controller (XBOX 360 For Windows)"));
    CHECK(!is_non_gamepad_peripheral("DualSense Wireless Controller"));
    CHECK(!is_non_gamepad_peripheral("Sony Interactive Entertainment Wireless Controller"));
    CHECK(!is_non_gamepad_peripheral("Nintendo Switch Pro Controller"));
    CHECK(!is_non_gamepad_peripheral("Joy-Con (L/R)"));
    CHECK(!is_non_gamepad_peripheral("8BitDo Pro 2"));
    CHECK(!is_non_gamepad_peripheral("Logitech Gamepad F310"));
    CHECK(!is_non_gamepad_peripheral("Thrustmaster eSwap Pro Controller"));
    CHECK(!is_non_gamepad_peripheral("Steam Virtual Gamepad"));

    // Device gate behavior across all three modes:
    // 1. KeyboardMouse rejects EVERYTHING (standard gamepad, flight stick, raw joystick).
    CHECK(!input_device_accepts(def, true, "Xbox Wireless Controller"));
    CHECK(!input_device_accepts(def, true, "HOTAS Warthog"));
    CHECK(!input_device_accepts(def, false, "Xbox Wireless Controller"));

    // 2. Auto requires SDL GameController mapping and rejects non-gamepad peripherals.
    GamepadSettings auto_s;
    auto_s.input_mode = InputDeviceMode::Auto;
    CHECK(input_device_accepts(auto_s, true, "Xbox Wireless Controller"));
    CHECK(input_device_accepts(auto_s, true, "DualSense Wireless Controller"));
    CHECK(!input_device_accepts(auto_s, false, "Xbox Wireless Controller"));
    CHECK(!input_device_accepts(auto_s, true, "Thrustmaster T.16000M FCS"));
    CHECK(!input_device_accepts(auto_s, true, "Logitech G29 Driving Force Racing Wheel"));

    // 3. SpecificDevice locks exclusively to the chosen name (even if it matches peripheral keywords).
    GamepadSettings spec_s;
    spec_s.input_mode = InputDeviceMode::SpecificDevice;
    spec_s.preferred_device = "DualSense Wireless Controller";
    CHECK(input_device_accepts(spec_s, true, "DualSense Wireless Controller"));
    CHECK(!input_device_accepts(spec_s, true, "Xbox Wireless Controller"));
    CHECK(!input_device_accepts(spec_s, false, "DualSense Wireless Controller"));

    GamepadSettings explicit_stick;
    explicit_stick.input_mode = InputDeviceMode::SpecificDevice;
    explicit_stick.preferred_device = "HOTAS Warthog Joystick";
    CHECK(input_device_accepts(explicit_stick, true, "HOTAS Warthog Joystick"));
    CHECK(!input_device_accepts(explicit_stick, true, "Xbox Wireless Controller"));
}

void test_resting_axis_drift_guard() {
    // Parked throttle / drifted stick on connect with 0 buttons held must stay completely inert.
    GamepadModel model;
    model.set_picture_size(1280, 720);
    model.sync_cursor(640, 360);
    model.set_connected(true, "Drifty Controller", true);
    CHECK(model.resting_axis_guard_active());

    GamepadInputSnapshot parked;
    parked.left_x = -1.0f;
    parked.right_y = 0.85f;
    parked.right_trigger = 0.90f;
    for (int i = 0; i < 10; ++i) {
        // Tiny electrical noise around parked position must NOT wake the controller.
        GamepadInputSnapshot jitter = parked;
        jitter.left_x = -0.96f;
        jitter.right_y = 0.82f;
        const auto acts = model.update(jitter, 0.05f, true, false, false);
        CHECK(acts.empty());
        CHECK(!model.active());
        CHECK(model.resting_axis_guard_active());
    }

    // Genuine movement delta >= 0.25 from resting baseline disarms guard and resumes normal input.
    GamepadInputSnapshot moved = parked;
    moved.right_y = 0.50f;  // delta 0.35 >= 0.25
    const auto wake_acts = model.update(moved, 0.05f, true, false, false);
    CHECK(!model.resting_axis_guard_active());
    CHECK(model.active());
    CHECK(!wake_acts.empty());

    // Pressing any button immediately disarms resting guard even when axes are parked.
    model.set_connected(true, "Drifty Controller", true);
    (void)model.update(parked, 0.05f, true, false, false);
    CHECK(model.resting_axis_guard_active());
    GamepadInputSnapshot btn_wake = parked;
    btn_wake.set(GamepadButton::South, true);
    const auto btn_acts = model.update(btn_wake, 0.05f, true, false, false);
    CHECK(!model.resting_axis_guard_active());
    CHECK(model.active());
    CHECK(!btn_acts.empty());

    // A normal centered controller disarms immediately on frame 0 with zero latency.
    model.set_connected(true, "Xbox Wireless Controller", true);
    const auto idle_acts = model.update(GamepadInputSnapshot{}, 0.05f, true, false, false);
    CHECK(idle_acts.empty());
    CHECK(!model.resting_axis_guard_active());
}

void test_settings_persistence_roundtrip() {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "ants_test_gamepad_settings.ini";
    std::error_code ec;
    std::filesystem::remove(tmp, ec);

    ConfigStore store;
    store.set_location(tmp.string());
    store.load();
    gm::MenuSettings s;
    CHECK(s.gamepad.input_mode == InputDeviceMode::KeyboardMouse);
    s.gamepad.input_mode = InputDeviceMode::SpecificDevice;
    s.gamepad.preferred_device = "Xbox Wireless Controller";
    s.gamepad.deadzone = 24;
    s.gamepad.sensitivity = 78;
    s.gamepad.glyphs = GamepadGlyphStyle::PlayStation;
    s.write(store, gm::kInputDevice);
    s.write(store, gm::kGamepadDeadzone);
    s.write(store, gm::kGamepadSensitivity);
    s.write(store, gm::kGamepadGlyphs);
    store.save();

    ConfigStore reloaded;
    reloaded.set_location(tmp.string());
    reloaded.load();
    gm::MenuSettings loaded;
    loaded.load(reloaded);
    CHECK(loaded.gamepad.input_mode == InputDeviceMode::SpecificDevice);
    CHECK(loaded.gamepad.preferred_device == "Xbox Wireless Controller");
    CHECK(loaded.gamepad.deadzone == 24);
    CHECK(loaded.gamepad.sensitivity == 78);
    CHECK(loaded.gamepad.glyphs == GamepadGlyphStyle::PlayStation);

    loaded.reset_all_to_defaults(reloaded);
    CHECK(loaded.gamepad.input_mode == InputDeviceMode::KeyboardMouse);
    CHECK(loaded.gamepad.preferred_device.empty());
    CHECK(loaded.gamepad.deadzone == GamepadSettings::kDefaultDeadzone);
    CHECK(loaded.gamepad.sensitivity == GamepadSettings::kDefaultSensitivity);
    CHECK(loaded.gamepad.glyphs == GamepadGlyphStyle::Auto);

    std::filesystem::remove(tmp, ec);
}

void test_compact_mobile_hud_non_overlap() {
    // Verify narrow/compact screen never overlaps own-anthill card + Hatch button with chat or minimap.
    ScreenLayout compact_screen;
    compact_screen.width = 640;
    compact_screen.height = 480;
    const hud_3d::Layout lay = hud_3d::Layout::compute(
        compact_screen, 64, 64,
        true, true,   // chat writable + open
        true, true,   // own-anthill selection card + hatch button visible
        false);
    CHECK(!rects_overlap(lay.selection_card, lay.chat_panel));
    CHECK(!rects_overlap(lay.selection_card, lay.minimap_frame));
    CHECK(!rects_overlap(lay.btn_hatch, lay.chat_panel));
    CHECK(!rects_overlap(lay.btn_hatch, lay.minimap_frame));
    CHECK(lay.selection_card.y >= lay.top_bar.bottom());
}

void test_headless_application_gamepad_integration() {
    ApplicationConfig cfg;
    cfg.headless = true;
    cfg.alone = true;
    cfg.start_in_map_select = false;
    cfg.start_menu = false;
    cfg.default_map_path = std::string(ANTS_SOURCE_DIR) + "/assets/maps/TREASURE.LVL";
    cfg.settings_path = (std::filesystem::temp_directory_path() / "ants_test_gamepad_app.ini").string();
    std::error_code ec;
    std::filesystem::remove(cfg.settings_path, ec);

    Application app;
    CHECK(app.init(cfg));
    app.run_frame_with_delta(0.016f);

    // Input device defaults strictly to Keyboard & Mouse Only (index 0, spec "kbm").
    CHECK(app.game_menu_get(gm::kInputDevice) == 0);
    CHECK(app.input_device_spec() == "kbm");
    CHECK(app.game_menu_enabled(gm::kInputDevice));
    const std::vector<std::string> dev_choices = app.game_menu_choices(gm::kInputDevice);
    CHECK(dev_choices.size() >= 2u && dev_choices[0] == "Keyboard & Mouse" && dev_choices[1] == "Auto (Controller)");
    CHECK(app.game_menu_set(gm::kInputDevice, 1, true));
    CHECK(app.game_menu_get(gm::kInputDevice) == 1);
    CHECK(app.input_device_spec() == "auto");
    CHECK(app.set_input_device_spec("device:DualSense Wireless Controller", true));
    CHECK(app.input_device_spec() == "device:DualSense Wireless Controller");
    const std::vector<std::string> with_saved = app.game_menu_choices(gm::kInputDevice);
    CHECK(with_saved.size() >= 3u && with_saved.back().find("DualSense Wireless Controller") != std::string::npos);
    CHECK(app.game_menu_get(gm::kInputDevice) == static_cast<int>(with_saved.size()) - 1);
    CHECK(!app.set_input_device_spec("not_a_real_mode", true));
    CHECK(app.set_input_device_spec("kbm", true));
    CHECK(app.game_menu_get(gm::kInputDevice) == 0);
    CHECK(app.input_device_spec() == "kbm");
    CHECK(!app.gamepad_model().connected());

    // Settings API exposes and updates gamepad settings cleanly.
    CHECK(app.game_menu_get(gm::kGamepadDeadzone) == GamepadSettings::kDefaultDeadzone);
    CHECK(app.game_menu_set(gm::kGamepadDeadzone, 20, true));
    CHECK(app.game_menu_get(gm::kGamepadDeadzone) == 20);
    CHECK(app.game_menu_set(gm::kGamepadSensitivity, 75, true));
    CHECK(app.game_menu_get(gm::kGamepadSensitivity) == 75);
    CHECK(app.game_menu_set(gm::kGamepadGlyphs, static_cast<int>(GamepadGlyphStyle::Nintendo), true));
    CHECK(app.game_menu_get(gm::kGamepadGlyphs) == static_cast<int>(GamepadGlyphStyle::Nintendo));
    CHECK(app.gamepad_model().settings().deadzone == 20);
    CHECK(app.gamepad_model().settings().sensitivity == 75);
    CHECK(app.gamepad_model().settings().glyphs == GamepadGlyphStyle::Nintendo);

    // Hold the cursor against an edge through multiple HUD scroll ticks.
    app.gamepad_model().set_connected(true, "Xbox Wireless Controller");
    const float cam_x_before = app.renderer().camera().x;
    GamepadInputSnapshot move;
    app.gamepad_model().set_picture_size(app.picture().w, app.picture().h);
    app.gamepad_model().sync_cursor(app.picture().w - 2, app.picture().h / 2);
    move.left_x = 1.0f;
    for (int i = 0; i < 4; ++i) {
        app.feed_gamepad_snapshot(move, 0.05f);
        app.handle_camera_panning(0.05f);
    }
    CHECK(app.gamepad_model().active());
    CHECK(app.renderer().camera().x == cam_x_before);
    app.set_stale_pointer_outside_for_test(true);
    const auto cursor = app.sync_cursor_visibility(CursorType::Attack);
    CHECK(cursor.draw_software_cursor);
    CHECK(cursor.cursor_type == CursorType::Attack);
    move.left_x = 0.0f;
    move.right_x = cam_x_before > 0 ? -1.0f : 1.0f;
    app.feed_gamepad_snapshot(move, 0.05f);
    CHECK(app.renderer().camera().x != cam_x_before);

    // Switching back to Keyboard & Mouse immediately disconnects physical controller & clears active cursor.
    CHECK(app.set_input_device_spec("kbm", true));
    CHECK(!app.gamepad_model().connected());
    CHECK(!app.gamepad_model().active());

    app.shutdown();
    std::filesystem::remove(cfg.settings_path, ec);
}

}  // namespace

int main(int, char**) {
    test_deadzone_and_sensitivity();
    test_glyph_detection_and_parsing();
    test_input_device_selection_and_peripheral_filter();
    test_resting_axis_drift_guard();
    test_in_match_gamepad_flows();
    test_menu_navigation_and_repeat();
    test_settings_persistence_roundtrip();
    test_compact_mobile_hud_non_overlap();
    test_headless_application_gamepad_integration();

    std::printf("test_gamepad: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
