#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ants_app/gamepad.hpp"
#include "ants_app/video_controls.hpp"
#include "ants_app/health_marks.hpp"

namespace ants::app {
class ConfigStore;
class HotkeyMap;
}

namespace ants::app::game_menu {

// The settings menu that Esc, Ctrl+O and the Options button open in a match (docs/GAME_MENU.md): the model, with no window and no SDL, so that a test can run it. It is the ONE list of rows (what a row is called,
// what it says, its range and default, which screens show it) that every skin of the menu draws: the page's panel (web/game_menu.js) gets it as one JSON text from describe_json(), and the desktop game's
// drawn panel (game_menu_panel.hpp) reads the same table. The values live where they always did (the original's sound, scroll and chat options, the zoom, the picture's shape, the
// fullscreen of the page): a row names its value, the skin shows it and asks the game to change it. Ten values are new: Master volume, Mute, the two of the ant health marks, the damage and heal numbers,
// Show FPS, Show ping, 3D Graphics quality, Shadows and Map zoom, kept in MenuSettings.

enum RowId : int {
    kMaster = 1,            // Master volume: multiplies every sound and the music; the original's Sound Volume and Music Volume stay as they are
    kMusic = 2,             // the original's Music Volume
    kEffects = 3,           // the original's Sound Volume
    kMute = 4,              // silences everything and keeps every slider where it is
    kFullscreen = 5,        // the page's own: the skin does it
    kPicture = 6,           // the picture's shape: the page's selector does it
    kLockMouse = 7,         // the browser's fullscreen mouse (Locked / Free): the page does it
    kAntHealth = 8,         // which ants wear a health mark (Hurt ants, All ants, Off: health::When; Ctrl+L flips Off and the last other choice), remembered
    kScroll = 9,            // the original's Scroll Speed
    kChat = 10,             // the original's Participate In Chat
    kVersion = 14,          // the version of the game (the skin knows it)
    kHealthStyle = 15,      // what the mark looks like (Bar, Number: health::Style), remembered
    kHealthChanges = 16,    // the damage and heal numbers over the ants (On, Off), remembered; no key
    kShowPing = 18,         // "ping NN ms" in the corner of a network game (On, Off: latency_corner.hpp), remembered; no key; in a match of a seat, not in a recording
    kShowFps = 19,          // the frame rate and its graph in the corner (On, Off), remembered; no key; off until a player switches it on; the version stays
    kCursorSize = 25,       // 3D pointer size slider (0..99, default 50 = 32 px @ 1x DPI), remembered; live-updating
    kGraphicsQuality = 26,  // 3D graphics quality preset (Low, Medium, High, Custom; default Medium on web unless GPU-detected, High on desktop), remembered; live-updating
    kShadows = 27,          // 3D dynamic sun shadows (Off, Low, High)
    kZoomEnabled = 28,      // Map wheel/pinch zoom enabled (On, Off; default On; Off locks view to original 1:1 FOV), remembered; live-updating
    kCantGoVolume = 29,     // Ant can't-go volume slider (0..100, default 50; 0 mutes all ant CantGo, 1..100 ducks repeats within 3.5s), remembered
    kDisplayMode = 30,      // Desktop display mode (Windowed, Borderless, Fullscreen; default Borderless), desktop-only, remembered
    kResolution = 31,       // Desktop window / exclusive fullscreen resolution stepper (enumerated from SDL_GetDisplayMode, dimmed in Borderless), desktop-only, remembered
    kChatFilter = 32,       // Match chat display filter (All chat, Team only; default All chat; News Flashes always stay visible), hidden in Watch/Replay, remembered; live-updating
    kWeatherVolume = 33,    // Ambient sound volume slider (0..100, default 50; 0 mutes nature, rain, snow wind, and thunder independently from SFX), remembered; live-updating
    kMonitor = 34,          // Desktop display selector for fullscreen and window placement (enumerated via SDL_GetNumVideoDisplays, dimmed on single monitor), desktop-only, remembered
    kTutorialBanner = 35,   // Lobby top-bar Interactive Tutorial shortcut visibility (On = shown, Off = hide_tutorial_banner=on in settings.ini), desktop-only, remembered
    kWebResolution = 38,    // Web internal render resolution ("auto" by default, or height tier "720p".."2160p"), web-only, page-owned dropdown, remembered under `web_resolution`
    kFpsLimit = 39,         // Frame rate limit (Unlimited = 0 with tear-free VSync, or 30 / 60 / 120 / 144 FPS), both desktop and web, remembered under `fps_limit`
    kGamepadDeadzone = 40,  // Controller analog stick deadzone percent (5..45, default 15), both desktop and web, remembered under `gamepad_deadzone`
    kGamepadSensitivity = 41, // Controller camera & virtual cursor sensitivity (10..100, default 50), both desktop and web, remembered under `gamepad_sensitivity`
    kGamepadGlyphs = 42,    // Controller button prompt glyph family (Auto, Xbox, PlayStation, Nintendo), both desktop and web, remembered under `gamepad_glyphs`
    kAutoPlayPotg = 43,     // Automatically play Play of the Game highlight clip on match end (default On), both desktop and web, remembered under `auto_play_potg`
    kAttackAlerts = 44,     // Automatic minimap under-attack pulses and off-screen alert audio cues (default On), both desktop and web, remembered under `attack_alerts`
    kScreenshotCursor = 45, // Native screenshot hotkeys omit the cursor by default.
    kScreenshotFolder = 46,
    kVisualStyle = 47,
    kTerrainDetail = 48,
    kLighting = 49,
    kParticles = 50,
    kAntSheen = 51,
    kResolutionScale = 52,
    kTouchSide = 53,
    kInputDevice = 54,      // Active physical input device mode ("kbm" default, "auto", or "device:<name>"), both desktop and web, remembered under `input_device`
};
inline constexpr const char* kDefaultWebResolution = "auto";
inline constexpr int32_t kDefaultFpsLimit = 0;  // 0 = Unlimited (tear-free VSync on desktop, native rAF on web)
/// Normalizes a stored web_resolution value ("auto", "720p".."2160p", "4k", or legacy "WxH") into a canonical tier token.
std::string normalize_web_resolution(const std::string& raw);
/// Maps a Frame rate limit choice index (0..4) to a cap in FPS (0 = Unlimited, 30, 60, 120, 144).
int32_t fps_limit_from_index(int index) noexcept;
/// Maps a cap in FPS (0, 30, 60, 120, 144) to a choice index (0..4). Unknown values return 0 (Unlimited).
int fps_limit_to_index(int32_t fps) noexcept;
/// Parses a frame rate limit word ("unlimited", "off", "0", "30", "60", "120", "144"; case-insensitive). Leaves `out` unchanged on failure.
bool parse_fps_limit(const std::string& text, int32_t& out) noexcept;
/// Canonical settings word ("unlimited", "30", "60", "120", "144") for a frame rate limit value.
const char* fps_limit_word(int32_t fps) noexcept;
#if defined(__EMSCRIPTEN__)
inline constexpr int32_t kDefaultGraphicsQuality = 1;  // Medium
inline constexpr bool kDefaultShadows = false;         // Real-time shadow maps off by default on Web (contact shadows stay on)
#else
inline constexpr int32_t kDefaultGraphicsQuality = 2;  // High
inline constexpr bool kDefaultShadows = true;
#endif

/// Desktop display mode: Windowed (0), Borderless fullscreen (1), or exclusive Fullscreen (2).
enum class DisplayMode : int32_t { Windowed = 0, Borderless = 1, Fullscreen = 2 };
/// Parses a display mode word ("windowed", "borderless", "fullscreen", or "0", "1", "2"; case-insensitive). Leaves `out` unchanged on failure.
bool parse_display_mode(const std::string& text, DisplayMode& out) noexcept;
/// Canonical settings word ("windowed", "borderless", "fullscreen") for a display mode value.
const char* display_mode_word(DisplayMode mode) noexcept;

/// Parses a 3D graphics quality word ("low", "medium", "high", "ultra", or "0", "1", "2", "3"; case-insensitive). Leaves `out` unchanged on failure.
bool parse_graphics_quality(const std::string& text, int32_t& out) noexcept;
/// Canonical settings word ("low", "medium", "high", "ultra") for a clamped graphics quality value (0..3).
const char* graphics_quality_word(int32_t quality) noexcept;

/// Match chat visibility filter: All chat (0) or Team only (1). News Flashes always stay visible.
enum class ChatFilter : uint8_t { All = 0, TeamOnly = 1 };
/// Parses a match chat filter word ("all", "team", or "0", "1"; case-insensitive). Leaves `out` unchanged on failure.
bool parse_chat_filter(const std::string& text, ChatFilter& out) noexcept;
/// Canonical settings word ("all", "team") for a match chat filter value.
const char* chat_filter_word(ChatFilter filter) noexcept;

// What the skin may ask of the game besides reading and changing a row (ants_menu_do): Leave game, desktop window fullscreen, Interactive Tutorial actions, Master Reset All Settings, and Reset Hotkeys
enum Action : int {
    kActLeave = 1,
    kActFullscreen = 3,
    kActStartTutorial = 4,
    kActRestartLesson = 5,
    kActResetAllSettings = 6,
    kActResetHotkeys = 7,
    kActRestartTutorial = 8,
};

// What the skin may read besides a row (ants_menu_get): 100 where the menu stands (-1: not now, 0: a match, 1: a recording or a live match that is watched), 101 whether something needs an answer
// first (a dialog of the match, a vote, a lost link, the results: the menu closes), 102 what Leave game would do (LeaveKind), 103 whether Interactive Tutorial mode is active (0/1)
enum Fact : int { kFactWhere = 100, kFactNeedsAnswer = 101, kFactLeave = 102, kFactTutorial = 103 };

enum class Section : uint8_t { Sound, Video, Interface, Controls, Game };
enum class Kind : uint8_t { Slider, Switch, Choice, Cycle, Button, Info };

enum Show : uint8_t {
    kShowWatch = 1,         // also in a recording or a live match that is watched (no seat, no sides: the Game section stays out)
    kShowWeb = 2,           // the browser build
    kShowDesktop = 4,       // the desktop build
    kShowLive = 8,          // a slider that acts while it is dragged (the others act at the release, as the original's do)
    kShowNew = 16,          // a row that did not exist before the menu: the skin tags it
    kShowPage = 32,         // its value is the page's: the page's own function does it, the game is not asked
};

struct Row {
    int id;
    const char* key;            // the name in the settings file and in the JSON (lower case)
    Section section;
    Kind kind;
    int min;                    // sliders
    int max;
    int def;
    uint8_t show;               // Show
    const char* label;
    const char* hint;           // the second line ("" for none)
    const char* words;          // a choice's words, and a switch's two (Off, On), separated by '|'; a button's own text
};

/// The rows in the order of the menu
const Row* rows(size_t& count) noexcept;
const Row* find_row(int id) noexcept;

/// What a screen shows of the table: the sections that a match (or a recording that is watched) has, in order, and the rows of one section that this build (`web`) shows there. The page's panel gets the same from
/// describe_json; the desktop's drawn panel asks here.
struct SectionInfo {
    Section section;
    const char* id;
    const char* label;
};
std::vector<SectionInfo> sections_for(bool watching);
std::vector<const Row*> rows_for(Section section, bool watching, bool web);

/// The Controls list (the keys and the mouse, docs/CONTROLS.md): the lines of each group. `keys` of a line: for the mouse and touch groups the words of the input ("Left click"); for the Keys group the keys
/// separated by '|', where a part that starts with '~' is the word between two keys ("Ctrl|N|~/|P" is Ctrl, N, "/", P). `play_only` leaves the line out of a recording.
enum class ControlGroup : uint8_t { Mouse, MouseWatch, Touch, TouchWatch, Keys, Gamepad, GamepadWatch };
struct ControlLine {
    const char* keys;
    const char* what;
    bool play_only;
};
const ControlLine* control_lines(ControlGroup group, size_t& count) noexcept;
const char* controls_note() noexcept;


/// What the skin of a screen is shown: a match (watching = false) or a recording / live match that is watched. `web` is the build.
/// One JSON text: {"v":1,"sections":[{"id","label"}],"rows":[...],"controls":{...},"hotkeys":[...],"words":{...}} (every text is escaped; no markup)
std::string describe_json(bool watching, bool web, const HotkeyMap* hotkeys = nullptr);

/// What Leave game does (the rules of the original's quit question, Application::confirm_quit)
enum class LeaveKind : int {
    EndsMatch = 0,      // a game on this computer against several sides, or alone: the match ends and is not saved
    DropOut = 1,        // a network match with two or more other sides: the player drops out, the others play on
    Forfeit = 2,        // exactly one other side is left: the player gives the match up, it ends for everybody
    Held = 3,           // the match is held (a seat is missing, the countdown, a lost link): the player leaves for good (as the quit dialog's Yes does), and is asked first like for any leave
    Watch = 4,          // a recording or a live match that is watched: back to the list, nothing is lost and nothing is asked
    Tutorial = 5,       // Interactive Tutorial mode: exits cleanly with no forfeit or loss confirmation
};
LeaveKind leave_kind(bool watching, bool held, bool networked, uint32_t other_sides, bool match_running) noexcept;
bool leave_needs_confirm(LeaveKind kind) noexcept;
/// The words of the question that Leave game asks, for a kind that asks
struct LeaveWords {
    const char* title;
    const char* body;
    const char* go;
};
LeaveWords leave_words(LeaveKind kind) noexcept;
/// The match is held (a seat is missing, the countdown runs, this machine is on its way back): the one rule of the quit dialog's Yes and of Leave game
bool match_is_held(bool networked, bool paused, bool catch_up, bool start_modal) noexcept;
/// A dialog of the match, the catch-up screen, or (in a network match) a vote or a lost link needs its answer first: the panel does not open over it and closes when one comes up
bool needs_answer(bool modal_open, bool catch_up, bool networked, bool vote_open, bool reconnecting) noexcept;

/// The new settings, remembered under their own names in the settings file (the original's names stay as they are)
struct MenuSettings {
    static constexpr int kMasterMax = 100;
    int32_t master{100};        // 0 .. 100, 100 is every sound and the music as they are
    int32_t weather_volume{50}; // 0 .. 100 (default 50; 0 mutes nature, rain, snow wind, and thunder ambience independently from SFX)
    int32_t cant_go_volume{50}; // 0 .. 100 (default 50; 0 mutes all ant CantGo, 1..100 ducks per-unit repeats within 3.5s)
    bool mute{false};
    health::Setting ant_health{};   // which ants wear a mark and how: hurt ants, a bar, for everybody until they choose
    bool health_changes{true};      // the damage and heal numbers (docs/VIEW_AND_HUD.md, "Damage and heal numbers"): on until a player switches them off
    bool show_ping{false};          // "ping NN ms" in the corner of a network game (docs/MULTIPLAYER.md): off until a player switches it on
    std::string screenshot_dir;
    bool include_cursor_in_screenshots{false};
    bool show_fps{false};           // the frame rate and its graph in the corner: off until a player switches it on (the version stays)
    int32_t cursor_size{50};        // 3D pointer size slider, 0 .. 99 (0 -> 18 px, 50 -> 32 px, 99 -> 64 px @ 1x DPI)
    int32_t graphics_quality{kDefaultGraphicsQuality};  // 3D graphics quality preset: 0 = Low, 1 = Medium, 2 = High, 3 = Ultra (default Medium on web unless GPU-detected, High on desktop)
    bool graphics_quality_explicit{false};              // true when `graphics_quality` was explicitly present in settings or chosen by the user
    VideoControls video{VideoControls::preset(kDefaultGraphicsQuality)};
    bool custom_video{false};
    void select_preset(int32_t tier) noexcept;
    void write_video(ConfigStore& store) const;
    int32_t fps_limit{kDefaultFpsLimit};                // frame rate limit in FPS: 0 = Unlimited (tear-free VSync), else 30, 60, 120, or 144
    bool touch_left{false};
    bool zoom_enabled{true};        // map wheel and pinch zoom: on until a player switches it off (Off locks to original 1:1 FOV)
    DisplayMode display_mode{DisplayMode::Borderless};  // desktop display mode: Windowed, Borderless, or exclusive Fullscreen
    bool display_mode_explicit{false};                  // true when `display_mode` was explicitly set in settings.ini (applies to both menus and matches)
    int32_t monitor{0};                                 // desktop target monitor index (0 .. 15, clamped to connected displays)
    std::string resolution{};                           // desktop window / exclusive fullscreen resolution ("WxH", empty = auto)
    std::string web_resolution{kDefaultWebResolution};    // web internal render resolution ("auto" by default, or height tier "720p".."2160p", stored under `web_resolution`)
    ChatFilter chat_filter{ChatFilter::All};            // match chat display filter: All chat or Team only (News Flashes stay visible)
    bool hide_tutorial_banner{false};                   // lobby top-bar Interactive Tutorial button dismissed (settings.ini key `hide_tutorial_banner=on|off`)
    GamepadSettings gamepad{};                          // controller deadzone (5..45%), sensitivity (10..100), and button prompt glyphs (Auto/Xbox/PS/Nintendo)
    bool auto_play_potg{true};                          // automatically play Play of the Game highlight clip when a match ends (`auto_play_potg=on|off`)
    bool attack_alerts{true};                           // automatic minimap under-attack pulses and off-screen alert audio cues (`attack_alerts=on|off`)

    static const char* key(int row_id) noexcept;                        // settings.ini key for MenuSettings rows ("" for any other row)
    /// An old `hp_numbers=off` (the numbers that this setting replaces) is read as Off when `ant_health` was never written; every other old value, and none, is the default (hurt ants, a bar)
    void load(const ConfigStore& store);
    void write(ConfigStore& store, int row_id) const;                   // writes one of the MenuSettings keys
    /// Resets all engine settings (audio, video, interface, game, hotkeys) to defaults and erases them from `store` while preserving player `name` and `server`.
    void reset_all_to_defaults(ConfigStore& store);
    /// The gain that master and mute give the whole mix: 0 when muted, else master (0 .. 100) over 100
    float gain() const noexcept;
};

}  // namespace ants::app::game_menu
