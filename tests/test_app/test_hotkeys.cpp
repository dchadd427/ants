// Customizable Hotkeys & Master Reset All Settings tests:
//   * All 13 default hotkey bindings, metadata catalog, parse/format canonicalization, macOS Cmd -> Ctrl;
//   * Reserved/bare-modifier chord rejection and duplicate-chord swap resolution (zero dropped bindings);
//   * ConfigStore::erase, HotkeyMap persistence round-trip (incl. permutation cycles), and MenuSettings::reset_all_to_defaults preserving name & server;
//   * game_menu::describe_json live hotkeys array;
//   * TutorialHintFormatter & TutorialDirector dynamic hotkey reflection;
//   * HUD 3D single-key hotkey dispatch when chat is closed vs chat-typing guard when chat is open;
//   * Application end-to-end single-key 3D SDL_EVENT_KEY_DOWN dispatch, hotkey set/reset, and Master Reset All Settings;
//   * GameMenuPanel interactive Controls tab capture, Esc cancel, swap notice, per-row Reset, Reset hotkeys, and Master Reset confirmation modal.
// Usage: test_hotkeys. Exit code 0 when every check passes.

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "ants_app/application.hpp"
#include "../../src/ants_app/print_screen_press.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/game_menu_panel.hpp"
#include "ants_app/hotkeys.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/tutorial_mode.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

using namespace ants;
using namespace ants::app;
namespace gm = ants::app::game_menu;

namespace {

int g_assert_count = 0;
int g_test_failures = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    const int before = g_test_failures;
    std::printf("[RUN ] %s\n", name);
    fn();
    if (g_test_failures == before) {
        std::printf("[PASS] %s\n", name);
    } else {
        std::printf("[FAIL] %s\n", name);
    }
}

}  // namespace

#include "../common/test_assert.hpp"

namespace {

class HotkeyTestHost final : public GameMenuHost {
public:
    int get(int what) override {
        if (what == gm::kFactLeave) return static_cast<int>(gm::LeaveKind::EndsMatch);
        return 0;
    }
    bool set(int, int, bool) override { return true; }
    bool act(int action) override {
        acts.push_back(action);
        if (action == gm::kActResetHotkeys) {
            hotkeys.reset_all();
            return true;
        }
        return true;
    }
    bool fullscreen() override { return false; }
    std::string version() override { return "v0.99.0"; }

    std::string hotkey_get(int id) override {
        if (id < 0 || static_cast<size_t>(id) >= kHotkeyActionCount) return {};
        return hotkeys.formatted(static_cast<HotkeyAction>(id));
    }
    int hotkey_set(int id, const std::string& chord, std::string* swapped_label) override {
        if (id < 0 || static_cast<size_t>(id) >= kHotkeyActionCount) return 0;
        const HotkeyBindResult r = hotkeys.set_from_string(static_cast<HotkeyAction>(id), chord);
        if (r.status == HotkeyBindStatus::Swapped && swapped_label != nullptr) {
            const HotkeyMeta* m = hotkey_meta(r.swapped_with);
            if (m != nullptr) *swapped_label = m->label;
        }
        return static_cast<int>(r.status);
    }
    bool hotkey_reset(int id) override {
        if (id < 0 || static_cast<size_t>(id) >= kHotkeyActionCount) return false;
        return hotkeys.reset_one(static_cast<HotkeyAction>(id)).status != HotkeyBindStatus::Invalid;
    }
    bool hotkey_reset_all() override {
        return act(gm::kActResetHotkeys);
    }

    HotkeyMap hotkeys;
    std::vector<int> acts;
};

class NullRenderer final : public IRenderer {
public:
    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_text(const std::string&, int32_t, int32_t, assets::ColorRGBA) override {}
    void set_hud_team(uint8_t) override {}
};

void click_rect(GameMenuPanel& panel, const LayoutRect& r) {
    const int32_t cx = r.x + r.w / 2;
    const int32_t cy = r.y + r.h / 2;
    panel.on_mouse_move(cx, cy);
    panel.on_mouse_down(cx, cy, 1);
    panel.on_mouse_up(cx, cy, 1);
}

const GameMenuPanel::Item* find_part(const std::vector<GameMenuPanel::Item>& list,
                                     GameMenuPanel::Part part, int row = -1) {
    for (const auto& it : list) {
        if (it.part == part && (row < 0 || it.row == row)) return &it;
    }
    return nullptr;
}

void test_print_screen_press() {
    PrintScreenPress press;
    using Action = PrintScreenPress::Action;
    ASSERT_TRUE(press.handle(true, false, false) == Action::Pass);
    ASSERT_TRUE(press.handle(true, true, true) == Action::Pass);
    ASSERT_TRUE(press.handle(false, true, false) == Action::Pass);
    ASSERT_TRUE(press.handle(true, true, false) == Action::Capture);
    ASSERT_TRUE(press.handle(true, true, false) == Action::Swallow);
    ASSERT_TRUE(press.handle(false, true, false) == Action::Swallow);
    ASSERT_TRUE(press.handle(false, true, false) == Action::Pass);
    ASSERT_TRUE(press.handle(true, true, false) == Action::Capture);
    ASSERT_TRUE(press.handle(false, false, false) == Action::Pass);
    ASSERT_TRUE(press.handle(true, true, false) == Action::Capture);
    ASSERT_TRUE(press.handle(false, true, true) == Action::Swallow);
}

void test_defaults_and_catalog() {
    const auto& cat = hotkey_catalog();
    ASSERT_EQ(cat.size(), size_t{13});

    struct Expected {
        HotkeyAction action;
        const char* key;
        const char* label;
        const char* def;
        bool play_only;
    };
    const Expected expected[13] = {
        {HotkeyAction::SelectAll,       "hotkey_select_all",    "Select all ants",       "Ctrl+A", true},
        {HotkeyAction::HomeHill,        "hotkey_home_hill",     "Home anthill",          "Ctrl+H", true},
        {HotkeyAction::NextAnt,         "hotkey_next_ant",      "Next ant",              "Ctrl+N", true},
        {HotkeyAction::PrevAnt,         "hotkey_prev_ant",      "Previous ant",          "Ctrl+P", true},
        {HotkeyAction::Stop,            "hotkey_stop",          "Stop ants",             "Ctrl+S", true},
        {HotkeyAction::HealthMarks,     "hotkey_health_marks",  "Health marks",          "Ctrl+L", false},
        {HotkeyAction::QuickPing,       "hotkey_quick_ping",    "Quick tactical ping",   "G",      true},
        {HotkeyAction::OpenSettings,    "hotkey_open_settings", "Open settings",         "Ctrl+O", false},
        {HotkeyAction::QuitDialog,      "hotkey_quit_dialog",   "Quit / Leave dialog",   "Ctrl+Q", false},
        {HotkeyAction::VoteWait,        "hotkey_vote_wait",     "Vote: Wait for player", "F2",     true},
        {HotkeyAction::VoteContinue,    "hotkey_vote_continue", "Vote: Continue match",  "F3",     true},
        {HotkeyAction::JumpAttackAlert, "hotkey_jump_alert",    "Jump to attack alert",  "Space",  true},
        {HotkeyAction::Screenshot,      "hotkey_screenshot",    "Take screenshot",  "F12",    false},
    };

    HotkeyMap map;
    ASSERT_FALSE(map.any_modified());
    for (size_t i = 0; i < 13; ++i) {
        ASSERT_TRUE(cat[i].action == expected[i].action);
        ASSERT_EQ(std::string(cat[i].ini_key), std::string(expected[i].key));
        ASSERT_EQ(std::string(cat[i].label), std::string(expected[i].label));
        ASSERT_EQ(std::string(cat[i].default_chord), std::string(expected[i].def));
        ASSERT_EQ(cat[i].play_only, expected[i].play_only);
        ASSERT_EQ(map.formatted(expected[i].action), std::string(expected[i].def));
        ASSERT_FALSE(map.is_modified(expected[i].action));
    }
    ASSERT_TRUE(hotkey_meta_by_id(-1) == nullptr);
    ASSERT_TRUE(hotkey_meta_by_id(13) == nullptr);
}

void test_parse_format_and_reserved() {
    HotkeyChord c{};
    ASSERT_TRUE(parse_hotkey_chord("shift+ctrl+a", c));
    ASSERT_EQ(format_hotkey_chord(c), std::string("Ctrl+Shift+A"));

    ASSERT_TRUE(parse_hotkey_chord("cmd+option+f9", c));
    ASSERT_EQ(format_hotkey_chord(c), std::string("Ctrl+Alt+F9"));

    ASSERT_TRUE(parse_hotkey_chord("Backquote", c));
    ASSERT_EQ(format_hotkey_chord(c), std::string("Backquote"));
    ASSERT_EQ(c.key, static_cast<int32_t>(SDLK_GRAVE));

    ASSERT_TRUE(parse_hotkey_chord("Space", c));
    ASSERT_EQ(format_hotkey_chord(c), std::string("Space"));

    // macOS Cmd (SDL_KMOD_GUI) unifies with Ctrl in both chord extraction and matching
    const HotkeyChord mac_a = hotkey_chord_from_sdl(SDLK_A, static_cast<uint16_t>(SDL_KMOD_LGUI));
    ASSERT_TRUE(mac_a.valid() && mac_a.ctrl && !mac_a.alt && !mac_a.shift && mac_a.key == SDLK_A);
    HotkeyMap map;
    ASSERT_TRUE(map.matches(HotkeyAction::SelectAll, SDLK_A, static_cast<uint16_t>(SDL_KMOD_LGUI)));
    ASSERT_TRUE(map.matches(HotkeyAction::SelectAll, 'A', static_cast<uint16_t>(SDL_KMOD_LCTRL | SDL_KMOD_CAPS)));
    ASSERT_FALSE(map.matches(HotkeyAction::SelectAll, SDLK_A, static_cast<uint16_t>(SDL_KMOD_NONE)));
    ASSERT_TRUE(map.matches(HotkeyAction::QuickPing, SDLK_G, static_cast<uint16_t>(SDL_KMOD_NONE)));
    ASSERT_FALSE(map.matches(HotkeyAction::QuickPing, SDLK_G, static_cast<uint16_t>(SDL_KMOD_LCTRL)));

    // Reserved / unsupported keys must be rejected
    ASSERT_TRUE(is_modifier_keycode(SDLK_LCTRL));
    ASSERT_TRUE(is_modifier_keycode(SDLK_RSHIFT));
    ASSERT_TRUE(is_modifier_keycode(SDLK_LGUI));
    ASSERT_FALSE(is_modifier_keycode(SDLK_A));

    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_LCTRL, SDL_KMOD_LCTRL).valid());
    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_ESCAPE, SDL_KMOD_NONE).valid());
    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_RETURN, SDL_KMOD_NONE).valid());
    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_KP_ENTER, SDL_KMOD_NONE).valid());
    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_BACKSPACE, SDL_KMOD_NONE).valid());
    ASSERT_TRUE(hotkey_chord_from_sdl(SDLK_F12, SDL_KMOD_NONE).valid());
    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_PRINTSCREEN, SDL_KMOD_NONE).valid());
    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_RETURN, SDL_KMOD_LALT).valid());
    ASSERT_FALSE(hotkey_chord_from_sdl(SDLK_F4, SDL_KMOD_LALT).valid());
    ASSERT_TRUE(hotkey_chord_from_sdl(SDLK_F4, SDL_KMOD_NONE).valid());

    for (const char* bad : {"", "Ctrl+", "Ctrl++A", "Escape", "Enter", "Backspace", "PrintScreen", "Alt+Enter", "Alt+F4", "A+Ctrl", "NoSuchKey"}) {
        HotkeyChord probe{SDLK_Z, false, false, false};
        ASSERT_FALSE(parse_hotkey_chord(bad, probe));
        ASSERT_EQ(probe.key, static_cast<int32_t>(SDLK_Z));  // unchanged on failure
    }
}

void test_conflict_swap_and_reset() {
    HotkeyMap map;

    // Bind Stop to Ctrl+A -> swaps cleanly with SelectAll
    const HotkeyBindResult r1 = map.set_from_string(HotkeyAction::Stop, "Ctrl+A");
    ASSERT_TRUE(r1.status == HotkeyBindStatus::Swapped);
    ASSERT_TRUE(r1.swapped_with == HotkeyAction::SelectAll);
    ASSERT_EQ(map.formatted(HotkeyAction::Stop), std::string("Ctrl+A"));
    ASSERT_EQ(map.formatted(HotkeyAction::SelectAll), std::string("Ctrl+S"));
    ASSERT_TRUE(map.is_modified(HotkeyAction::Stop));
    ASSERT_TRUE(map.is_modified(HotkeyAction::SelectAll));

    // Bind Stop to single key S (no conflict)
    const HotkeyBindResult r2 = map.set_from_string(HotkeyAction::Stop, "S");
    ASSERT_TRUE(r2.status == HotkeyBindStatus::Bound);
    ASSERT_EQ(map.formatted(HotkeyAction::Stop), std::string("S"));

    // Reset Stop -> takes Ctrl+S back from SelectAll via swap (zero duplicate chords!)
    const HotkeyBindResult r3 = map.reset_one(HotkeyAction::Stop);
    ASSERT_TRUE(r3.status == HotkeyBindStatus::Swapped);
    ASSERT_TRUE(r3.swapped_with == HotkeyAction::SelectAll);
    ASSERT_EQ(map.formatted(HotkeyAction::Stop), std::string("Ctrl+S"));
    ASSERT_EQ(map.formatted(HotkeyAction::SelectAll), std::string("S"));

    // Invalid bind leaves map untouched
    const HotkeyBindResult bad = map.set_from_string(HotkeyAction::Stop, "Alt+F4");
    ASSERT_TRUE(bad.status == HotkeyBindStatus::Invalid);
    ASSERT_EQ(map.formatted(HotkeyAction::Stop), std::string("Ctrl+S"));

    // F12.17: Auxiliary mouse buttons (Mouse3 / Mouse4 / Mouse5 + aliases & modifiers) bind, match, and swap cleanly;
    // Left & Right mouse buttons stay reserved for core RTS selection/orders.
    ASSERT_EQ(hotkey_keycode_for_mouse_button(SDL_BUTTON_LEFT), 0);
    ASSERT_EQ(hotkey_keycode_for_mouse_button(SDL_BUTTON_RIGHT), 0);
    ASSERT_EQ(hotkey_keycode_for_mouse_button(SDL_BUTTON_MIDDLE), kHotkeyMouseMiddle);
    ASSERT_EQ(hotkey_keycode_for_mouse_button(SDL_BUTTON_X1), kHotkeyMouse4);
    ASSERT_EQ(hotkey_keycode_for_mouse_button(SDL_BUTTON_X2), kHotkeyMouse5);
    const HotkeyChord m4 = hotkey_chord_from_sdl_mouse(SDL_BUTTON_X1, 0);
    ASSERT_TRUE(m4.valid());
    ASSERT_EQ(format_hotkey_chord(m4), std::string("Mouse4"));
    const HotkeyChord sm5 = hotkey_chord_from_sdl_mouse(SDL_BUTTON_X2, SDL_KMOD_SHIFT);
    ASSERT_EQ(format_hotkey_chord(sm5), std::string("Shift+Mouse5"));
    ASSERT_TRUE(map.set_from_string(HotkeyAction::Stop, "Mouse4").status == HotkeyBindStatus::Bound);
    ASSERT_TRUE(map.matches(HotkeyAction::Stop, kHotkeyMouse4, 0));
    ASSERT_FALSE(map.matches(HotkeyAction::Stop, kHotkeyMouse5, 0));
    ASSERT_TRUE(map.set_from_string(HotkeyAction::QuickPing, "m4").status == HotkeyBindStatus::Swapped);
    ASSERT_EQ(map.formatted(HotkeyAction::QuickPing), std::string("Mouse4"));
    ASSERT_EQ(map.formatted(HotkeyAction::Stop), std::string("G"));
    ASSERT_TRUE(map.set_from_string(HotkeyAction::HomeHill, "MiddleClick").status == HotkeyBindStatus::Bound);
    ASSERT_EQ(map.formatted(HotkeyAction::HomeHill), std::string("Mouse3"));

    map.reset_all();
    ASSERT_FALSE(map.any_modified());
    ASSERT_EQ(map.formatted(HotkeyAction::SelectAll), std::string("Ctrl+A"));
    ASSERT_EQ(map.formatted(HotkeyAction::Stop), std::string("Ctrl+S"));
}

void test_config_store_roundtrip_and_master_reset() {
    ConfigStore store;
    HotkeyMap map;

    // 3-way permutation cycle + single-key rebind
    ASSERT_TRUE(map.set_from_string(HotkeyAction::SelectAll, "Ctrl+H").status == HotkeyBindStatus::Swapped);
    ASSERT_TRUE(map.set_from_string(HotkeyAction::HomeHill, "Ctrl+N").status == HotkeyBindStatus::Swapped);
    ASSERT_TRUE(map.set_from_string(HotkeyAction::Stop, "S").status == HotkeyBindStatus::Bound);
    map.save(store);

    ASSERT_EQ(store.get_string("hotkey_select_all", "", 32), std::string("Ctrl+H"));
    ASSERT_EQ(store.get_string("hotkey_home_hill", "", 32), std::string("Ctrl+N"));
    ASSERT_EQ(store.get_string("hotkey_next_ant", "", 32), std::string("Ctrl+A"));
    ASSERT_EQ(store.get_string("hotkey_stop", "", 32), std::string("S"));
    ASSERT_FALSE(store.has("hotkey_quit_dialog"));  // unmodified keys are not bloated into INI

    // Round-trip through serialised INI text
    ConfigStore parsed;
    parsed.parse(store.serialise());
    parsed.set_string("hotkey_vote_wait", "Alt+F4");  // invalid entry ignored safely
    HotkeyMap reloaded;
    reloaded.load(parsed);
    ASSERT_EQ(reloaded.formatted(HotkeyAction::SelectAll), std::string("Ctrl+H"));
    ASSERT_EQ(reloaded.formatted(HotkeyAction::HomeHill), std::string("Ctrl+N"));
    ASSERT_EQ(reloaded.formatted(HotkeyAction::NextAnt), std::string("Ctrl+A"));
    ASSERT_EQ(reloaded.formatted(HotkeyAction::Stop), std::string("S"));
    ASSERT_EQ(reloaded.formatted(HotkeyAction::VoteWait), std::string("F2"));

    // Master Reset All Settings erases all engine & hotkey keys while preserving name & server
    store.set_string("name", "CommanderAnt", false);
    store.set_string("server", "play.playants.org", false);
    store.set_int("master", 42);
    store.set_int("Music Volume", 20);
    store.set_int("Sound Volume", 30);
    store.set_int("weather_volume", 15);
    store.set_int("cant_go_volume", 10);
    store.set_string("mute", "on", false);
    store.set_string("display_mode", "windowed", false);
    store.set_string("fullscreen", "off", false);
    store.set_int("monitor", 2);
    store.set_string("resolution", "1280x720", false);
    store.set_string("web_resolution", "2560x1440", false);
    store.set_string("graphics_quality", "low", false);
    store.set_string("shadows", "off", false);
    for (const char* key : {"video_custom", "visual_style", "terrain_detail", "lighting", "particles", "ant_sheen", "resolution_scale"}) {
        store.set_string(key, "1", false);
    }
    store.set_string("aspect", "4:3", false);
    store.set_string("ant_health", "off", false);
    store.set_string("hp_numbers", "off", false);
    store.set_string("ant_health_style", "number", false);
    store.set_string("health_changes", "off", false);
    store.set_string("show_fps", "on", false);
    store.set_string("show_ping", "on", false);
    store.set_int("Scroll Speed", 88);
    store.set_string("zoom_enabled", "off", false);
    store.set_string("zoom", "0.500", false);
    store.set_int("cursor_size", 90);
    store.set_string("chat_filter", "team", false);
    store.set_string("hide_tutorial_banner", "on", false);
    store.set_string("attack_alerts", "off", false);
    store.set_int("Participate In Chat", 0);
    store.set_int("Show Quick Help at Startup", 0);
    store.set_string("Quick Chat F9", "custom", false);
    store.save();

    gm::MenuSettings ms;
    ms.load(store);
    ASSERT_EQ(ms.master, 42);
    ASSERT_TRUE(ms.mute);
    ASSERT_TRUE(ms.hide_tutorial_banner);
    ASSERT_EQ(ms.web_resolution, std::string("1440p"));

    ms.reset_all_to_defaults(store);
    ASSERT_EQ(ms.master, 100);
    ASSERT_EQ(ms.weather_volume, 50);
    ASSERT_EQ(ms.cant_go_volume, 50);
    ASSERT_FALSE(ms.mute);
    ASSERT_TRUE(ms.display_mode == gm::DisplayMode::Borderless);
    ASSERT_FALSE(ms.display_mode_explicit);
    ASSERT_EQ(ms.monitor, 0);
    ASSERT_TRUE(ms.resolution.empty());
    ASSERT_EQ(ms.web_resolution, std::string("auto"));
    ASSERT_EQ(ms.graphics_quality, gm::kDefaultGraphicsQuality);
    ASSERT_FALSE(ms.graphics_quality_explicit);
    ASSERT_TRUE(ms.video.shadows == 2);
    ASSERT_FALSE(ms.custom_video);
    ASSERT_EQ(ms.video.scaled(1920), 1920);
    ASSERT_TRUE(ms.zoom_enabled);
    ASSERT_EQ(ms.cursor_size, 50);
    ASSERT_TRUE(ms.chat_filter == gm::ChatFilter::All);
    ASSERT_FALSE(ms.hide_tutorial_banner);
    ASSERT_TRUE(ms.attack_alerts);

    for (const char* erased : {
             "master", "Music Volume", "Sound Volume", "weather_volume", "cant_go_volume", "mute",
             "display_mode", "fullscreen", "monitor", "resolution", "web_resolution", "graphics_quality", "shadows", "aspect",
             "video_custom", "visual_style", "terrain_detail", "lighting", "particles", "ant_sheen", "resolution_scale",
             "ant_health", "hp_numbers", "ant_health_style", "health_changes", "show_fps", "show_ping",
             "Scroll Speed", "zoom_enabled", "zoom", "cursor_size", "chat_filter", "hide_tutorial_banner", "attack_alerts",
             "Participate In Chat", "Show Quick Help at Startup", "Quick Chat F9",
             "hotkey_select_all", "hotkey_home_hill", "hotkey_next_ant", "hotkey_stop"}) {
        ASSERT_FALSE(store.has(erased));
    }
    ASSERT_EQ(store.get_string("name", "", 64), std::string("CommanderAnt"));
    ASSERT_EQ(store.get_string("server", "", 64), std::string("play.playants.org"));
}

void test_describe_json_hotkeys() {
    HotkeyMap map;
    map.set_from_string(HotkeyAction::Stop, "Space");
    const std::string json = gm::describe_json(false, true, &map);
    ASSERT_TRUE(json.find("\"hotkeys\":[") != std::string::npos);
    ASSERT_TRUE(json.find("{\"id\":4,\"key\":\"hotkey_stop\",\"label\":\"Stop ants\",\"chord\":\"Space\",\"def\":\"Ctrl+S\",\"playOnly\":1}") != std::string::npos);
    ASSERT_TRUE(json.find("{\"id\":6,\"key\":\"hotkey_quick_ping\",\"label\":\"Quick tactical ping\",\"chord\":\"G\",\"def\":\"G\",\"playOnly\":1}") != std::string::npos);
    ASSERT_TRUE(json.find("{\"id\":11,\"key\":\"hotkey_jump_alert\",\"label\":\"Jump to attack alert\",\"chord\":\"Ctrl+S\",\"def\":\"Space\",\"playOnly\":1}") != std::string::npos);
}

void test_tutorial_hint_formatter_dynamic() {
    TutorialHintFormatter default_fmt;
    ASSERT_EQ(default_fmt.home_hill_key(), std::string("Ctrl+H"));
    ASSERT_EQ(default_fmt.select_hill(), std::string("Click Hill / Ctrl+H"));
    ASSERT_EQ(default_fmt.stop_order(), std::string("Ctrl+S"));

    HotkeyMap custom;
    custom.set_from_string(HotkeyAction::HomeHill, "H");
    custom.set_from_string(HotkeyAction::Stop, "X");
    TutorialHintFormatter dyn_fmt(TutorialControlScheme::Authentic1998, &custom);
    ASSERT_EQ(dyn_fmt.home_hill_key(), std::string("H"));
    ASSERT_EQ(dyn_fmt.select_hill(), std::string("Click Hill / H"));
    ASSERT_EQ(dyn_fmt.stop_order(), std::string("X"));

    const std::string tut_path = std::string(ANTS_SOURCE_DIR) + "/assets/tutorial/TUTORIAL.LVL";
    assets::LevelData level;
    assets::LevelValidation verdict;
    ASSERT_TRUE(level.load_from_file(tut_path, &verdict, assets::LevelLimits::for_play_extended()));
    sim::SimulationEngine sim;
    sim.init(level, 1337u, 0x03u);

    TutorialDirector dir;
    dir.start(sim, TutorialControlScheme::Authentic1998, &custom);
    dir.jump_to_lesson(sim, TutorialLessonId::PowerUpMastery, true);
    dir.update(sim, TutorialSelectionView{}, 0.05f);
    ASSERT_EQ(dir.hints().stop_order(), std::string("X"));
    ASSERT_EQ(dir.hints().select_hill(), std::string("Click Hill / H"));
}

void test_hud_single_key_3d_dispatch_and_chat_guard() {
    const std::string map_path = std::string(ANTS_SOURCE_DIR) + "/assets/maps/TINY.LVL";
    assets::LevelData level;
    assets::LevelValidation verdict;
    ASSERT_TRUE(level.load_from_file(map_path, &verdict, assets::LevelLimits::for_play_extended()));
    sim::SimulationEngine sim;
    sim.init(level, 42u, 0x0Fu);

    HotkeyMap custom;
    ASSERT_TRUE(custom.set_from_string(HotkeyAction::SelectAll, "A").status == HotkeyBindStatus::Bound);
    ASSERT_TRUE(custom.set_from_string(HotkeyAction::HomeHill, "H").status == HotkeyBindStatus::Bound);
    ASSERT_TRUE(custom.set_from_string(HotkeyAction::HealthMarks, "L").status == HotkeyBindStatus::Bound);
    ASSERT_TRUE(custom.set_from_string(HotkeyAction::OpenSettings, "O").status == HotkeyBindStatus::Bound);

    HUD hud;
    hud.set_modern_3d_hud(true);
    hud.init(0);
    hud.set_hotkeys(&custom);
    int menu_requests = 0;
    hud.set_on_menu_request([&]() { ++menu_requests; });

    ViewportCamera cam{};
    cam.viewport_w = 960;
    cam.viewport_h = 540;

    // 3D mode with chat CLOSED: single-key rebinds must fire directly
    ASSERT_FALSE(hud.chat_takes_text());
    ASSERT_TRUE(hud.handle_key_down(SDLK_A, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_FALSE(hud.get_selected_ant_ids().empty());

    ASSERT_TRUE(hud.handle_key_down(SDLK_H, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_TRUE(hud.get_selected_ant_ids().empty());
    ASSERT_EQ(hud.get_selected_base_team_id(), 0);

    const health::When before_health = hud.ant_health().when;
    ASSERT_TRUE(hud.handle_key_down(SDLK_L, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_NE(hud.ant_health().when, before_health);

    ASSERT_TRUE(hud.handle_key_down(SDLK_O, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(menu_requests, 1);

    // Open 3D chat with Enter: typing 'a' goes to chat_input_ and must NOT select ants
    ASSERT_TRUE(hud.handle_key_down(SDLK_RETURN, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_TRUE(hud.chat_takes_text());
    hud.clear_selection();
    ASSERT_TRUE(hud.handle_key_down(SDLK_A, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(hud.get_chat_input(), std::string("a"));
    ASSERT_TRUE(hud.get_selected_ant_ids().empty());
}

void test_application_single_key_3d_and_master_reset() {
    namespace fs = std::filesystem;
    const fs::path tmp_ini = fs::temp_directory_path() / "ants_test_hotkeys_reset.ini";
    {
        std::ofstream out(tmp_ini, std::ios::binary | std::ios::trunc);
        out << "name=AntAce\n"
            << "server=play.playants.org\n"
            << "master=35\n"
            << "mute=on\n"
            << "Music Volume=15\n"
            << "Sound Volume=25\n"
            << "weather_volume=10\n"
            << "cant_go_volume=0\n"
            << "shadows=off\n"
            << "hide_tutorial_banner=on\n"
            << "hotkey_select_all=A\n"
            << "hotkey_stop=S\n"
            << "hotkey_quick_ping=Q\n";
    }

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    ApplicationConfig cfg;
    cfg.headless = true;
    cfg.start_in_map_select = false;
    cfg.lan_port = 0;
    cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
    cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
    cfg.midi_path = std::string(ANTS_SOURCE_DIR) + "/assets/audio/midi/INTRO.MID";
    cfg.default_map_path = std::string(ANTS_SOURCE_DIR) + "/assets/maps/TINY.LVL";
    cfg.settings_path = tmp_ini.string();
    cfg.random_seed = 1337u;

    {
        Application app;
        ASSERT_TRUE(app.init(cfg));
        app.hud().dismiss_match_start_modal();
        app.hud().set_modern_3d_hud(true);

        ASSERT_EQ(app.hotkeys().formatted(HotkeyAction::SelectAll), std::string("A"));
        ASSERT_EQ(app.hotkeys().formatted(HotkeyAction::Stop), std::string("S"));
        ASSERT_EQ(app.hotkeys().formatted(HotkeyAction::QuickPing), std::string("Q"));
        ASSERT_EQ(app.menu_settings().master, 35);
        ASSERT_TRUE(app.menu_settings().mute);

        // Unmodified single-key rebinds pass Application::handle_key_down in 3D mode while chat is closed
        ASSERT_FALSE(app.hud().chat_takes_text());
        app.hud().clear_selection();
        SDL_KeyboardEvent ev{};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key = SDLK_A;
        ev.mod = SDL_KMOD_NONE;
        app.handle_key_down(ev);
        ASSERT_FALSE(app.hud().get_selected_ant_ids().empty());

        ev.key = SDLK_Q;
        app.handle_key_down(ev);
        ASSERT_TRUE(app.hud().is_quick_ping_armed());
        app.hud().cancel_ping_wheel();

        // Runtime hotkey set + reset hotkeys action (7)
        ASSERT_EQ(app.game_menu_hotkey_set(static_cast<int>(HotkeyAction::Stop), "X"), 1);
        ASSERT_EQ(app.game_menu_hotkey_get(static_cast<int>(HotkeyAction::Stop)), std::string("X"));
        ASSERT_TRUE(app.game_menu_do(gm::kActResetHotkeys));
        ASSERT_EQ(app.game_menu_hotkey_get(static_cast<int>(HotkeyAction::Stop)), std::string("Ctrl+S"));
        ASSERT_FALSE(app.hotkeys().any_modified());

        // Master Reset All Settings action (6) restores live state & persists clean INI keeping name/server
        ASSERT_TRUE(app.game_menu_do(gm::kActResetAllSettings));
        ASSERT_EQ(app.menu_settings().master, 100);
        ASSERT_FALSE(app.menu_settings().mute);
        ASSERT_TRUE(app.menu_settings().video.shadows == 2);
        ASSERT_FALSE(app.menu_settings().hide_tutorial_banner);
        ASSERT_EQ(app.hud().get_sound_volume(), 100);
        ASSERT_EQ(app.hud().get_music_volume(), 65);
        ASSERT_FALSE(app.hotkeys().any_modified());
        app.shutdown();
    }

    ConfigStore after;
    after.set_location(tmp_ini.string());
    ASSERT_TRUE(after.load());
    ASSERT_EQ(after.get_string("name", "", 64), std::string("AntAce"));
    ASSERT_EQ(after.get_string("server", "", 64), std::string("play.playants.org"));
    ASSERT_FALSE(after.has("master"));
    ASSERT_FALSE(after.has("mute"));
    ASSERT_FALSE(after.has("Music Volume"));
    ASSERT_FALSE(after.has("Sound Volume"));
    ASSERT_FALSE(after.has("hide_tutorial_banner"));
    ASSERT_FALSE(after.has("hotkey_select_all"));
    ASSERT_FALSE(after.has("hotkey_stop"));

    std::error_code ec;
    fs::remove(tmp_ini, ec);
}

void test_game_menu_panel_controls_and_reset_modal() {
    for (const bool mode_3d : {false, true}) {
        HotkeyTestHost host;
        GameMenuPanel panel(host);
        panel.set_style_3d(mode_3d);
        panel.set_picture(960, 540, 1.0);
        panel.open(false);

        NullRenderer renderer;
        panel.render(renderer, 0);

        auto scroll_find_rect = [&](GameMenuPanel::Part part, int row, LayoutRect& out) -> bool {
            for (int s = 0; s < 16; ++s) {
                const auto list = panel.items();
                if (const auto* it = find_part(list, part, row)) {
                    out = it->rect;
                    return true;
                }
                panel.on_wheel(-1);
            }
            return false;
        };

        // Switch to Controls tab (tab 3)
        LayoutRect ctrl_tab_rect{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::Tab, 3, ctrl_tab_rect));
        click_rect(panel, ctrl_tab_rect);
        ASSERT_EQ(panel.tab(), 3);

        // Scroll to bring Stop ants (id 4) into view and click its binding button
        LayoutRect stop_rect{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::HotkeyBind, static_cast<int>(HotkeyAction::Stop), stop_rect));
        click_rect(panel, stop_rect);
        ASSERT_EQ(panel.capturing_hotkey(), static_cast<int>(HotkeyAction::Stop));

        // Bare modifier keeps capture active; Esc cancels capture without closing panel
        panel.on_key(SDLK_LCTRL, false, SDL_KMOD_LCTRL);
        ASSERT_EQ(panel.capturing_hotkey(), static_cast<int>(HotkeyAction::Stop));
        panel.on_key(SDLK_ESCAPE, false, SDL_KMOD_NONE);
        ASSERT_EQ(panel.capturing_hotkey(), -1);
        ASSERT_TRUE(panel.is_open());

        // Re-enter capture: reserved Enter shows error and stays in capture; valid 'S' binds and exits capture
        LayoutRect stop_rect2{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::HotkeyBind, static_cast<int>(HotkeyAction::Stop), stop_rect2));
        click_rect(panel, stop_rect2);
        panel.on_key(SDLK_RETURN, false, SDL_KMOD_NONE);
        ASSERT_EQ(panel.capturing_hotkey(), static_cast<int>(HotkeyAction::Stop));
        ASSERT_FALSE(panel.hotkey_notice().empty());
        panel.on_key(SDLK_S, false, SDL_KMOD_NONE);
        ASSERT_EQ(panel.capturing_hotkey(), -1);
        ASSERT_EQ(host.hotkeys.formatted(HotkeyAction::Stop), std::string("S"));

        // Per-row Reset button now appears for modified Stop row (scroll if notice banner shifted row below viewport)
        LayoutRect rst_stop_rect{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::HotkeyReset, static_cast<int>(HotkeyAction::Stop), rst_stop_rect));
        click_rect(panel, rst_stop_rect);
        ASSERT_EQ(host.hotkeys.formatted(HotkeyAction::Stop), std::string("Ctrl+S"));

        // Swap test via panel UI: re-query live rect (scrolling if needed) and bind Stop to Ctrl+A -> swaps with Select all ants
        LayoutRect stop_rect3{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::HotkeyBind, static_cast<int>(HotkeyAction::Stop), stop_rect3));
        click_rect(panel, stop_rect3);
        panel.on_key(SDLK_A, false, SDL_KMOD_LCTRL);
        ASSERT_EQ(host.hotkeys.formatted(HotkeyAction::Stop), std::string("Ctrl+A"));
        ASSERT_EQ(host.hotkeys.formatted(HotkeyAction::SelectAll), std::string("Ctrl+S"));
        ASSERT_TRUE(panel.hotkey_notice().find("Swapped with Select all ants") != std::string::npos);

        LayoutRect screenshot_rect{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::HotkeyBind, static_cast<int>(HotkeyAction::Screenshot), screenshot_rect));
        click_rect(panel, screenshot_rect);
        panel.on_key(SDLK_F8, false, SDL_KMOD_LCTRL);
        ASSERT_TRUE(host.hotkeys.matches(HotkeyAction::Screenshot, SDLK_F8, SDL_KMOD_RCTRL));
        ASSERT_FALSE(host.hotkeys.matches(HotkeyAction::Screenshot, SDLK_F12, SDL_KMOD_NONE));

        // Scroll back up to Reset hotkeys button and reset all bindings
        for (int s = 0; s < 16; ++s) panel.on_wheel(1);
        LayoutRect reset_hk_rect{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::ResetHotkeys, -1, reset_hk_rect));
        click_rect(panel, reset_hk_rect);
        ASSERT_FALSE(host.hotkeys.any_modified());

        ASSERT_TRUE(host.hotkeys.matches(HotkeyAction::Screenshot, SDLK_F12, SDL_KMOD_NONE));

        // Switch to Game tab (tab 4) and exercise Master Reset confirmation modal
        LayoutRect game_tab_rect{};
        ASSERT_TRUE(scroll_find_rect(GameMenuPanel::Part::Tab, 4, game_tab_rect));
        click_rect(panel, game_tab_rect);
        ASSERT_EQ(panel.tab(), 4);

        const auto game_items = panel.items();
        const auto* reset_all_btn = find_part(game_items, GameMenuPanel::Part::ResetAll);
        ASSERT_TRUE(reset_all_btn != nullptr);
        click_rect(panel, reset_all_btn->rect);
        ASSERT_TRUE(panel.asking_reset_all());
        ASSERT_TRUE(panel.is_open());

        const auto modal_items = panel.items();
        ASSERT_TRUE(find_part(modal_items, GameMenuPanel::Part::ResetAllCancel) != nullptr);
        ASSERT_TRUE(find_part(modal_items, GameMenuPanel::Part::ResetAllConfirm) != nullptr);
        ASSERT_TRUE(find_part(modal_items, GameMenuPanel::Part::Tab) == nullptr);

        // Esc cancels modal without firing kActResetAllSettings
        host.acts.clear();
        panel.on_key(SDLK_ESCAPE, false, SDL_KMOD_NONE);
        ASSERT_FALSE(panel.asking_reset_all());
        ASSERT_TRUE(panel.is_open());
        ASSERT_TRUE(host.acts.empty());

        // Confirm fires kActResetAllSettings (action 6)
        click_rect(panel, find_part(panel.items(), GameMenuPanel::Part::ResetAll)->rect);
        ASSERT_TRUE(panel.asking_reset_all());
        click_rect(panel, find_part(panel.items(), GameMenuPanel::Part::ResetAllConfirm)->rect);
        ASSERT_FALSE(panel.asking_reset_all());
        ASSERT_TRUE(host.acts.size() == 1u && host.acts[0] == gm::kActResetAllSettings);

        panel.render(renderer, 16);
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    run_test_case("print_screen_press", test_print_screen_press);
    run_test_case("defaults_and_catalog", test_defaults_and_catalog);
    run_test_case("parse_format_and_reserved", test_parse_format_and_reserved);
    run_test_case("conflict_swap_and_reset", test_conflict_swap_and_reset);
    run_test_case("config_store_roundtrip_and_master_reset", test_config_store_roundtrip_and_master_reset);
    run_test_case("describe_json_hotkeys", test_describe_json_hotkeys);
    run_test_case("tutorial_hint_formatter_dynamic", test_tutorial_hint_formatter_dynamic);
    run_test_case("hud_single_key_3d_dispatch_and_chat_guard", test_hud_single_key_3d_dispatch_and_chat_guard);
    run_test_case("application_single_key_3d_and_master_reset", test_application_single_key_3d_and_master_reset);
    run_test_case("game_menu_panel_controls_and_reset_modal", test_game_menu_panel_controls_and_reset_modal);

    std::printf("\nTotal assertions: %d, failures: %d\n", g_assert_count, g_test_failures);
    return g_test_failures == 0 ? 0 : 1;
}
