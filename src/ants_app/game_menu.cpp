#include "ants_app/game_menu.hpp"

#include <algorithm>
#include <array>
#include <cctype>

#include "ants_app/canvas_layout.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/hotkeys.hpp"
#include "ants_app/window_layout.hpp"

namespace ants::app::game_menu {

namespace {

constexpr uint8_t kBoth = kShowWeb | kShowDesktop;

// The picture row's words are made from the shape table (canvas_layout.hpp kAspectTable), so that a new shape needs no edit here: "Classic 4:3|3:2|16:10|16:9|20:9|21:9|32:9". A fixed buffer, filled at
// compile time (a table that outgrows it does not compile). The page shows them as a dropdown whose entries it builds from its own copy of the table (web/shapes.js), with the canvas size added.
struct PictureText {
    char chars[160]{};
    size_t size{0};
    constexpr void put(const char* text) {
        for (const char* p = text; *p != '\0'; ++p) chars[size++] = *p;      // (past the buffer: out of bounds, so no compile)
    }
};
constexpr PictureText picture_words() {
    PictureText out;
    for (size_t i = 0; i < kAspectTable.size(); ++i) {
        if (i > 0) out.put("|");
        out.put(kAspectTable[i].label);
    }
    return out;
}
constexpr PictureText kPictureWords = picture_words();

// The table. Texts are plain ASCII with no markup (a skin puts them in with its text calls). The original's own names stay in the hints, so that a player who knows the options window finds them.
constexpr std::array<Row, 43> kRows = {{
    {kMaster, "master", Section::Sound, Kind::Slider, 0, 100, 100, kBoth | kShowWatch | kShowLive, "Master volume", "Everything you hear", ""},
    {kMusic, "music", Section::Sound, Kind::Slider, 0, 100, 65, kBoth | kShowWatch | kShowLive, "Music volume", "The original's \"Music Volume\"", ""},
    {kEffects, "effects", Section::Sound, Kind::Slider, 0, 100, 100, kBoth | kShowWatch, "Sound effects volume", "The original's \"Sound Volume\"", ""},
    {kWeatherVolume, "weather_volume", Section::Sound, Kind::Slider, 0, 100, 50, kBoth | kShowWatch | kShowLive, "Ambient sound", "Nature, rain, snow wind, and thunder ambience (0 mutes)", ""},
    {kCantGoVolume, "cant_go_volume", Section::Sound, Kind::Slider, 0, 100, 50, kBoth | kShowWatch, "Ant can't-go volume", "Volume when a single unit says can't go multiple times in a row (0 mutes)", ""},
    {kMute, "mute", Section::Sound, Kind::Switch, 0, 1, 0, kBoth | kShowWatch, "Mute everything", "One switch; your volumes stay as they are", "Off|On"},
    {kDisplayMode, "display_mode", Section::Video, Kind::Choice, 0, 2, static_cast<int>(DisplayMode::Borderless), kShowDesktop | kShowWatch, "Display mode", "Windowed, borderless, or fullscreen", "Windowed|Borderless|Fullscreen"},
    {kMonitor, "monitor", Section::Video, Kind::Cycle, 0, 0, 0, kShowDesktop | kShowWatch, "Monitor", "Display used for fullscreen and window placement", ""},
    {kResolution, "resolution", Section::Video, Kind::Cycle, 0, 0, 0, kShowDesktop | kShowWatch, "Resolution", "Window / display size (Native in Borderless)", ""},
    {kFullscreen, "fullscreen", Section::Video, Kind::Button, 0, 0, 0, kShowWeb | kShowWatch | kShowPage, "Fullscreen", "Same as the Fullscreen button; Alt+Enter in the desktop app", "Enter fullscreen|Leave fullscreen"},
    {kPicture, "picture", Section::Video, Kind::Choice, 0, static_cast<int>(kAspectTable.size()) - 1, aspect_place(kWebDefaultAspect), kShowWeb | kShowWatch | kShowPage, "Picture shape", "The shape of the picture; the match goes on", kPictureWords.chars},
    {kWebResolution, "web_resolution", Section::Video, Kind::Choice, 0, 0, 0, kShowWeb | kShowWatch | kShowPage, "Render resolution", "Sharpness for active shape; Auto uses quality cap", "Auto"},
    {kLockMouse, "lockmouse", Section::Video, Kind::Choice, 0, 1, 0, kShowWeb | kShowWatch | kShowPage, "Fullscreen mouse", "Browser only; holds the mouse inside the picture", "Locked|Free"},
    {kGraphicsQuality, "graphics_quality", Section::Video, Kind::Choice, 0, 3, kDefaultGraphicsQuality, kBoth | kShowWatch, "Quality Preset", "Choose a starting point or tune each setting", "Low|Medium|High|Custom"},
    {kVisualStyle, "visual_style", Section::Video, Kind::Choice, 0, 2, VideoControls::preset(kDefaultGraphicsQuality).visual_style, kBoth | kShowWatch, "Visual Style", "Surface texture and color clarity", "Stylized (Classic)|Balanced|Detailed"},
    {kShadows, "shadows", Section::Video, Kind::Choice, 0, 2, VideoControls::preset(kDefaultGraphicsQuality).shadows, kBoth | kShowWatch, "Shadows", "Dynamic sun shadows", "Off|Low|High"},
    {kTerrainDetail, "terrain_detail", Section::Video, Kind::Choice, 0, 2, VideoControls::preset(kDefaultGraphicsQuality).terrain_detail, kBoth | kShowWatch, "Terrain Detail", "Grass, pebbles and ground texture", "Off|Low|High"},
    {kLighting, "lighting", Section::Video, Kind::Choice, 0, 2, VideoControls::preset(kDefaultGraphicsQuality).lighting, kBoth | kShowWatch, "Lighting & Atmosphere", "Rim light and reflections", "Minimal|Standard|Rich"},
    {kParticles, "particles", Section::Video, Kind::Choice, 0, 2, VideoControls::preset(kDefaultGraphicsQuality).particles, kBoth | kShowWatch, "Particles & Weather VFX", "Effect density and storm detail", "Low|Standard|High"},
    {kAntSheen, "ant_sheen", Section::Video, Kind::Choice, 0, 1, VideoControls::preset(kDefaultGraphicsQuality).ant_sheen, kBoth | kShowWatch, "Ant Surface Sheen", "Highlights on ant shells", "Matte (Classic)|Glossy"},
    {kResolutionScale, "resolution_scale", Section::Video, Kind::Choice, 0, 2, VideoControls::preset(kDefaultGraphicsQuality).resolution_scale, kBoth | kShowWatch, "Resolution Scale", "3D scene only. HUD stays sharp.", "50%|75%|100%"},
    {kFpsLimit, "fps_limit", Section::Video, Kind::Choice, 0, 4, 0, kBoth | kShowWatch, "Frame rate limit", "Cap frame rate (Unlimited uses VSync)", "Unlimited|30|60|120|144"},
    {kAntHealth, "ant_health", Section::Interface, Kind::Choice, 0, 2, static_cast<int>(health::When::Hurt), kBoth | kShowWatch, "Ant health", "Shows hit points: a bar over the ant, or a number at its lower right. Every ant has 10 at most.", "Hurt ants|All ants|Off"},
    {kHealthStyle, "ant_health_style", Section::Interface, Kind::Choice, 0, 1, static_cast<int>(health::Style::Bar), kBoth | kShowWatch, "Show health as", "A small bar over the ant, or a number at its lower right", "Bar|Number"},
    {kHealthChanges, "health_changes", Section::Interface, Kind::Switch, 0, 1, 1, kBoth | kShowWatch, "Damage & heal numbers", "A small -N over an ant that loses hit points and +N over one that is healed at its hill", "Off|On"},
    {kShowFps, "show_fps", Section::Interface, Kind::Switch, 0, 1, 0, kBoth | kShowWatch, "Show FPS", "The frame rate and its graph, in the corner", "Off|On"},
    {kShowPing, "show_ping", Section::Interface, Kind::Switch, 0, 1, 0, kBoth, "Show ping", "Your ping to the server, in network games. Click or tap it to see everyone's.", "Off|On"},
    {kCursorSize, "cursor_size", Section::Interface, Kind::Slider, 0, 99, 50, kBoth | kShowWatch | kShowLive, "Cursor size", "Size of the 3D pointer (18 to 64 px)", ""},
    {kScroll, "scroll", Section::Controls, Kind::Slider, 0, 99, 50, kBoth | kShowWatch, "Map scroll speed", "Edge scrolling; the original's \"Scroll Speed\"", ""},
    {kTouchSide, "touch_side", Section::Controls, Kind::Choice, 0, 1, 0, kBoth, "Touch thumb side", "Dock Box Select and Paint on this side. Tap once or hold to lock.", "Right|Left"},
    {kZoomEnabled, "zoom_enabled", Section::Controls, Kind::Switch, 0, 1, 1, kBoth | kShowWatch, "Map zoom", "Wheel and pinch zoom; Off locks view to original 1:1 field of view", "Off|On"},
    {kInputDevice, "input_device", Section::Controls, Kind::Cycle, 0, 0, 0, kBoth | kShowWatch, "Input device", "Keyboard & Mouse ignores controllers and flight sticks", ""},
    {kGamepadDeadzone, "gamepad_deadzone", Section::Controls, Kind::Slider, GamepadSettings::kMinDeadzone, GamepadSettings::kMaxDeadzone, GamepadSettings::kDefaultDeadzone, kBoth | kShowWatch | kShowLive, "Controller deadzone", "Analog stick deadzone percent (5 to 45%)", ""},
    {kGamepadSensitivity, "gamepad_sensitivity", Section::Controls, Kind::Slider, GamepadSettings::kMinSensitivity, GamepadSettings::kMaxSensitivity, GamepadSettings::kDefaultSensitivity, kBoth | kShowWatch | kShowLive, "Controller sensitivity", "Stick camera pan and virtual cursor speed", ""},
    {kGamepadGlyphs, "gamepad_glyphs", Section::Controls, Kind::Choice, 0, 3, 0, kBoth | kShowWatch, "Controller prompts", "Button icon labels (Auto detects connected controller)", "Auto|Xbox|PlayStation|Nintendo"},
    {kChatFilter, "chat_filter", Section::Game, Kind::Choice, 0, 1, 0, kBoth, "Match chat", "Show all match chat or only messages with your team", "All chat|Team only"},
    {kTutorialBanner, "hide_tutorial_banner", Section::Game, Kind::Switch, 0, 1, 1, kBoth | kShowWatch, "Tutorial banner", "Show the Interactive Tutorial shortcut in the lobby bar", "Off|On"},
    {kAutoPlayPotg, "auto_play_potg", Section::Game, Kind::Switch, 0, 1, 1, kBoth | kShowWatch, "Auto-play Play of the Game", "Play the match highlight clip automatically before the scorecard", "Off|On"},
    {kAttackAlerts, "attack_alerts", Section::Game, Kind::Switch, 0, 1, 1, kBoth | kShowWatch, "Attack alerts", "Minimap under-attack pulses and off-screen alert sound", "Off|On"},
    {kScreenshotCursor, "include_cursor_in_screenshots", Section::Game, Kind::Switch, 0, 1, 0, kShowDesktop | kShowWatch, "Include cursor in screenshots", "Include the pointer in saved PNGs. Off by default.", "Off|On"},
    {kScreenshotFolder, "screenshot_dir", Section::Game, Kind::Choice, 0, 1, 0, kShowDesktop | kShowWatch, "Screenshot folder", "Pictures/Ants & Uncles", "Default|Choose..."},
    {kChat, "chat", Section::Game, Kind::Switch, 0, 1, 1, kBoth, "Participate in chat", "The original's option", "Off|On"},
    {kVersion, "version", Section::Game, Kind::Info, 0, 0, 0, kBoth, "Version", "", ""},
}};

struct SectionName {
    Section section;
    const char* id;
    const char* label;
    bool in_watch;
};
constexpr std::array<SectionName, 5> kSections = {{
    {Section::Sound, "sound", "Sound", true},
    {Section::Video, "video", "Video", true},
    {Section::Interface, "interface", "Interface", true},
    {Section::Controls, "controls", "Controls", true},
    {Section::Game, "game", "Game", true},
}};

constexpr std::array<ControlLine, 6> kMouse = {{{"Left click", "Select, order", false}, {"Right click", "Special order, move", false}, {"Drag", "Rubber band", false}, {"Wheel", "Zoom", false},
                                                  {"Middle button", "Reset zoom", false}, {"Screen edge", "Scroll the map", false}}};
constexpr std::array<ControlLine, 4> kMouseWatch = {{{"Wheel", "Zoom", false}, {"Middle button", "Reset zoom", false}, {"Screen edge", "Scroll the map", false}, {"Minimap", "Move the view", false}}};
constexpr std::array<ControlLine, 7> kTouch = {{{"Tap", "Select or order", false}, {"Hold, then lift", "Right click", false}, {"Drag", "Pan map", false}, {"Double tap", "All yours in view", false}, {"Box Select / Paint", "Next drag", false}, {"Hold button", "Lock, tap to exit", false}, {"Pinch", "Zoom", false}}};
constexpr std::array<ControlLine, 3> kTouchWatch = {{{"Two fingers", "Move the map", false}, {"Pinch", "Zoom", false}, {"Minimap", "Move the view", false}}};
constexpr std::array<ControlLine, 10> kKeys = {{{"Esc", "Deselect; then this menu", false}, {"Enter", "Send chat", true}, {"Ctrl|A", "Select all ants", true},
                                                  {"Ctrl|H", "Home hill", true}, {"Ctrl|N|~/|P", "Next / previous ant", true}, {"Ctrl|S", "Stop", true}, {"Ctrl|L", "Health marks", false},
                                                  {"Ctrl|O", "This menu", false}, {"Ctrl|Q", "Quit question", false}, {"F2|~/|F3", "Vote (network match)", true}}};
constexpr std::array<ControlLine, 9> kGamepad = {{{"Right stick", "Pan the camera", false}, {"Left stick", "Move cursor / aim ping", false},
                                                  {"A / RT (hold)", "Select, box-select drag", true}, {"LT / Y", "Order / class ability", true},
                                                  {"X / B", "Stop ants / cancel", true}, {"LB / RB", "Prev / next ant", true},
                                                  {"RS / View (hold)", "Radial ping wheel", true}, {"D-pad", "Zoom / Hill / Select all", false},
                                                  {"Start", "Pause / Settings menu", false}}};
constexpr std::array<ControlLine, 4> kGamepadWatch = {{{"Right stick", "Pan the camera", false}, {"Left stick", "Move virtual cursor", false},
                                                       {"D-pad Up / Down", "Zoom in / out", false}, {"Start", "Settings menu", false}}};

const char* kind_name(Kind kind) noexcept {
    switch (kind) {
        case Kind::Slider: return "slider";
        case Kind::Switch: return "switch";
        case Kind::Choice: return "choice";
        case Kind::Cycle:  return "cycle";
        case Kind::Button: return "button";
        case Kind::Info:   return "info";
    }
    return "info";
}

void put_string(std::string& out, const char* text) {
    out += '"';
    for (const char* p = text; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 0x20) out += ' ';
        else out += static_cast<char>(c);
    }
    out += '"';
}

void put_words(std::string& out, const char* words) {
    out += '[';
    bool first = true;
    for (const char* p = words; *p != '\0';) {
        const char* end = p;
        while (*end != '\0' && *end != '|') ++end;
        if (!first) out += ',';
        first = false;
        put_string(out, std::string(p, end).c_str());
        p = *end == '|' ? end + 1 : end;
    }
    out += ']';
}

bool shown(const Row& row, bool watching, bool web) noexcept {
    if (watching && (row.show & kShowWatch) == 0) return false;
    return (row.show & (web ? kShowWeb : kShowDesktop)) != 0;
}

bool section_shown(Section section, bool watching) noexcept {
    for (const SectionName& s : kSections) {
        if (s.section == section) return !watching || s.in_watch;
    }
    return false;
}

}  // namespace

const Row* rows(size_t& count) noexcept {
    count = kRows.size();
    return kRows.data();
}

const Row* find_row(int id) noexcept {
    for (const Row& row : kRows) {
        if (row.id == id) return &row;
    }
    return nullptr;
}

std::vector<SectionInfo> sections_for(bool watching) {
    std::vector<SectionInfo> out;
    for (const SectionName& s : kSections) {
        if (section_shown(s.section, watching)) out.push_back(SectionInfo{s.section, s.id, s.label});
    }
    return out;
}

std::vector<const Row*> rows_for(Section section, bool watching, bool web) {
    std::vector<const Row*> out;
    for (const Row& row : kRows) {
        if (row.section == section && shown(row, watching, web) && section_shown(row.section, watching)) out.push_back(&row);
    }
    return out;
}

const ControlLine* control_lines(ControlGroup group, size_t& count) noexcept {
    switch (group) {
        case ControlGroup::Mouse:      count = kMouse.size(); return kMouse.data();
        case ControlGroup::MouseWatch: count = kMouseWatch.size(); return kMouseWatch.data();
        case ControlGroup::Touch:      count = kTouch.size(); return kTouch.data();
        case ControlGroup::TouchWatch:   count = kTouchWatch.size(); return kTouchWatch.data();
        case ControlGroup::Gamepad:      count = kGamepad.size(); return kGamepad.data();
        case ControlGroup::GamepadWatch: count = kGamepadWatch.size(); return kGamepadWatch.data();
        case ControlGroup::Keys:         break;
    }
    count = kKeys.size();
    return kKeys.data();
}

const char* controls_note() noexcept { return "On a Mac, Cmd works as Ctrl."; }

LeaveWords leave_words(LeaveKind kind) noexcept {
    return LeaveWords{kind == LeaveKind::Forfeit ? "Forfeit and leave?" : "Leave the game?",
                      kind == LeaveKind::Forfeit ? "You give up this match. It ends now for everybody and counts as a loss for you."
                      : kind == LeaveKind::DropOut ? "You will drop out. Your ants are lost, the others play on, and you cannot come back to this match."
                      : kind == LeaveKind::Held ? "The match is held. You leave it for good and cannot come back to this match."
                                                : "This match ends. Your game is not saved.",
                      kind == LeaveKind::Forfeit ? "Forfeit" : "Leave game"};
}

std::string describe_json(bool watching, bool web, const HotkeyMap* hotkeys) {
    std::string out = "{\"v\":1,\"sections\":[";
    bool first = true;
    for (const SectionName& s : kSections) {
        if (!section_shown(s.section, watching)) continue;
        if (!first) out += ',';
        first = false;
        out += "{\"id\":";
        put_string(out, s.id);
        out += ",\"label\":";
        put_string(out, s.label);
        out += '}';
    }
    out += "],\"rows\":[";
    first = true;
    for (const Row& row : kRows) {
        if (!shown(row, watching, web) || !section_shown(row.section, watching)) continue;
        if (!first) out += ',';
        first = false;
        out += "{\"id\":" + std::to_string(row.id) + ",\"key\":";
        put_string(out, row.key);
        out += ",\"sec\":";
        for (const SectionName& s : kSections) {
            if (s.section == row.section) put_string(out, s.id);
        }
        out += ",\"kind\":";
        put_string(out, kind_name(row.kind));
        out += ",\"label\":";
        put_string(out, row.label);
        out += ",\"hint\":";
        put_string(out, row.hint);
        const int tier = web ? 1 : 2;
        const auto defaults = VideoControls::preset(tier);
        int row_def = row.def;
        switch (row.id) {
            case kGraphicsQuality: row_def = tier; break;
            case kVisualStyle: row_def = defaults.visual_style; break;
            case kShadows: row_def = defaults.shadows; break;
            case kTerrainDetail: row_def = defaults.terrain_detail; break;
            case kLighting: row_def = defaults.lighting; break;
            case kParticles: row_def = defaults.particles; break;
            case kAntSheen: row_def = defaults.ant_sheen; break;
            case kResolutionScale: row_def = defaults.resolution_scale; break;
            default: break;
        }
        out += ",\"min\":" + std::to_string(row.min) + ",\"max\":" + std::to_string(row.max) + ",\"def\":" + std::to_string(row_def) + ",\"words\":";
        put_words(out, row.words);
        out += std::string(",\"live\":") + ((row.show & kShowLive) != 0 ? "1" : "0") + ",\"new\":" + ((row.show & kShowNew) != 0 ? "1" : "0") + ",\"page\":" + ((row.show & kShowPage) != 0 ? "1" : "0") + '}';
    }
    // The Controls list (docs/CONTROLS.md): [keys, what, play_only] for each group
    out += "],\"controls\":{";
    const auto put_group = [&](const char* name, ControlGroup group) {
        size_t n = 0;
        const ControlLine* lines = control_lines(group, n);
        out += '"';
        out += name;
        out += "\":[";
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) out += ',';
            out += '[';
            put_string(out, lines[i].keys);
            out += ',';
            put_string(out, lines[i].what);
            out += lines[i].play_only ? ",1]" : ",0]";
        }
        out += ']';
    };
    put_group("mouse", ControlGroup::Mouse);
    out += ',';
    put_group("mouseWatch", ControlGroup::MouseWatch);
    out += ',';
    put_group("touch", ControlGroup::Touch);
    out += ',';
    put_group("touchWatch", ControlGroup::TouchWatch);
    out += ',';
    put_group("keys", ControlGroup::Keys);
    out += ',';
    put_group("gamepad", ControlGroup::Gamepad);
    out += ',';
    put_group("gamepadWatch", ControlGroup::GamepadWatch);
    out += ",\"note\":";
    put_string(out, controls_note());
    // Active rebindable keyboard hotkeys (11 actions shared 1-to-1 with settings.ini, Desktop Controls tab, Electron Lobby, and Web /play)
    out += "},\"hotkeys\":";
    const HotkeyMap& active_hotkeys = (hotkeys != nullptr) ? *hotkeys : HotkeyMap::defaults();
    active_hotkeys.append_json(out);
    // The words that are not a row's: the footer's notes, the tags of a screen that is watched, Resume and Leave, and the question that Leave asks (one entry for each LeaveKind: "asks" says whether it asks, and the words are only there when it does)
    out += ",\"words\":{\"title\":\"Settings\",\"resume\":\"Resume\",\"leave\":\"Leave game\",\"back\":\"Back to the matches\",\"close\":\"Close the settings\",\"esc\":\"closes\","
           "\"note\":\"The game keeps running while this menu is open.\","
           "\"noteReplay\":\"The replay keeps playing. Pause it with the bar.\",\"noteLive\":\"The match keeps playing.\","
           "\"tagReplay\":\"Watching a replay\",\"tagLive\":\"Watching live\",\"stay\":\"Stay in the game\",\"deciding\":\"The game keeps running while you decide.\","
           "\"ask\":[";
    constexpr std::array<LeaveKind, 6> kKinds = {LeaveKind::EndsMatch, LeaveKind::DropOut, LeaveKind::Forfeit, LeaveKind::Held, LeaveKind::Watch, LeaveKind::Tutorial};
    first = true;
    for (const LeaveKind kind : kKinds) {
        if (!first) out += ',';
        first = false;
        out += "{\"kind\":" + std::to_string(static_cast<int>(kind)) + ",\"asks\":" + (leave_needs_confirm(kind) ? "1" : "0");     // (a kind that asks nothing has no words)
        if (!leave_needs_confirm(kind)) {
            out += '}';
            continue;
        }
        const LeaveWords words = leave_words(kind);
        out += ",\"title\":";
        put_string(out, words.title);
        out += ",\"body\":";
        put_string(out, words.body);
        out += ",\"go\":";
        put_string(out, words.go);
        out += '}';
    }
    out += "]}}";
    return out;
}

LeaveKind leave_kind(bool watching, bool held, bool networked, uint32_t other_sides, bool match_running) noexcept {
    if (watching) return LeaveKind::Watch;
    if (held) return LeaveKind::Held;
    if (match_running && other_sides == 1) return LeaveKind::Forfeit;
    if (networked && other_sides >= 2) return LeaveKind::DropOut;
    return LeaveKind::EndsMatch;
}

bool match_is_held(bool networked, bool paused, bool catch_up, bool start_modal) noexcept {
    return networked && (paused || catch_up || start_modal);
}

bool needs_answer(bool modal_open, bool catch_up, bool networked, bool vote_open, bool reconnecting) noexcept {
    return modal_open || catch_up || (networked && (vote_open || reconnecting));
}

bool leave_needs_confirm(LeaveKind kind) noexcept {
    return kind != LeaveKind::Watch && kind != LeaveKind::Tutorial;
}

bool parse_graphics_quality(const std::string& text, int32_t& out) noexcept {
    const auto iequals = [&](const char* target) noexcept {
        size_t i = 0;
        for (; i < text.size() && target[i] != '\0'; ++i) {
            if (std::tolower(static_cast<unsigned char>(text[i])) != static_cast<unsigned char>(target[i])) return false;
        }
        return i == text.size() && target[i] == '\0';
    };
    if (iequals("low") || iequals("0")) { out = 0; return true; }
    if (iequals("medium") || iequals("1")) { out = 1; return true; }
    if (iequals("high") || iequals("2")) { out = 2; return true; }
    if (iequals("ultra") || iequals("3")) { out = 3; return true; }
    return false;
}

const char* graphics_quality_word(int32_t quality) noexcept {
    switch (std::clamp<int32_t>(quality, 0, 3)) {
        case 0:  return "low";
        case 1:  return "medium";
        case 2:  return "high";
        default: return "ultra";
    }
}

int32_t fps_limit_from_index(int index) noexcept {
    switch (index) {
        case 1:  return 30;
        case 2:  return 60;
        case 3:  return 120;
        case 4:  return 144;
        default: return 0;
    }
}

int fps_limit_to_index(int32_t fps) noexcept {
    switch (fps) {
        case 30:  return 1;
        case 60:  return 2;
        case 120: return 3;
        case 144: return 4;
        default:  return 0;
    }
}

bool parse_fps_limit(const std::string& text, int32_t& out) noexcept {
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0) ++start;
    size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) --end;
    std::string norm;
    norm.reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        norm.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(text[i]))));
    }
    if (norm.size() > 3 && norm.compare(norm.size() - 3, 3, "fps") == 0) {
        norm.resize(norm.size() - 3);
        while (!norm.empty() && std::isspace(static_cast<unsigned char>(norm.back())) != 0) norm.pop_back();
    }
    if (norm == "unlimited" || norm == "off" || norm == "none" || norm == "0") { out = 0; return true; }
    if (norm == "30")  { out = 30;  return true; }
    if (norm == "60")  { out = 60;  return true; }
    if (norm == "120") { out = 120; return true; }
    if (norm == "144") { out = 144; return true; }
    return false;
}

const char* fps_limit_word(int32_t fps) noexcept {
    switch (fps) {
        case 30:  return "30";
        case 60:  return "60";
        case 120: return "120";
        case 144: return "144";
        default:  return "unlimited";
    }
}

bool parse_display_mode(const std::string& text, DisplayMode& out) noexcept {
    const auto iequals = [&](const char* target) noexcept {
        size_t i = 0;
        for (; i < text.size() && target[i] != '\0'; ++i) {
            if (std::tolower(static_cast<unsigned char>(text[i])) != static_cast<unsigned char>(target[i])) return false;
        }
        return i == text.size() && target[i] == '\0';
    };
    if (iequals("windowed") || iequals("0")) { out = DisplayMode::Windowed; return true; }
    if (iequals("borderless") || iequals("1")) { out = DisplayMode::Borderless; return true; }
    if (iequals("fullscreen") || iequals("2")) { out = DisplayMode::Fullscreen; return true; }
    return false;
}

const char* display_mode_word(DisplayMode mode) noexcept {
    switch (mode) {
        case DisplayMode::Windowed:   return "windowed";
        case DisplayMode::Borderless: return "borderless";
        case DisplayMode::Fullscreen: return "fullscreen";
    }
    return "borderless";
}

bool parse_chat_filter(const std::string& text, ChatFilter& out) noexcept {
    const auto iequals = [&](const char* target) noexcept {
        size_t i = 0;
        for (; i < text.size() && target[i] != '\0'; ++i) {
            if (std::tolower(static_cast<unsigned char>(text[i])) != static_cast<unsigned char>(target[i])) return false;
        }
        return i == text.size() && target[i] == '\0';
    };
    if (iequals("all") || iequals("0")) { out = ChatFilter::All; return true; }
    if (iequals("team") || iequals("1")) { out = ChatFilter::TeamOnly; return true; }
    return false;
}

const char* chat_filter_word(ChatFilter filter) noexcept {
    switch (filter) {
        case ChatFilter::All:      return "all";
        case ChatFilter::TeamOnly: return "team";
    }
    return "all";
}

std::string normalize_web_resolution(const std::string& raw) {
    size_t start = 0;
    while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start])) != 0) ++start;
    size_t end = raw.size();
    while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1])) != 0) --end;
    if (start >= end) return kDefaultWebResolution;

    std::string text;
    text.reserve(end - start);
    for (size_t i = start; i < end; ++i) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c == ',') {
            text.push_back('x');
        } else if (c == 0xC3u && i + 1 < end && static_cast<unsigned char>(raw[i + 1]) == 0x97u) {
            text.push_back('x');
            ++i;
        } else {
            text.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    if (text == "auto" || text == "native") return "auto";
    if (text == "720p" || text == "900p" || text == "1080p" || text == "1440p" || text == "2160p") return text;
    if (text == "4k") return "2160p";

    std::string compact;
    compact.reserve(text.size());
    for (char c : text) {
        if (std::isspace(static_cast<unsigned char>(c)) == 0) compact.push_back(c);
    }
    int32_t rw = 0;
    int32_t rh = 0;
    std::string why;
    if (parse_window_size(compact, rw, rh, why) && rw >= 640 && rh >= 480 && rw <= 100000 && rh <= 100000) {
        if (rh <= 810) return "720p";
        if (rh <= 990) return "900p";
        if (rh <= 1260) return "1080p";
        if (rh <= 1800) return "1440p";
        return "2160p";
    }
    return kDefaultWebResolution;
}

const char* MenuSettings::key(int row_id) noexcept {
    switch (row_id) {
        case kMaster:          return "master";
        case kWeatherVolume:   return "weather_volume";
        case kCantGoVolume:    return "cant_go_volume";
        case kMute:            return "mute";
        case kDisplayMode:     return "display_mode";
        case kMonitor:         return "monitor";
        case kResolution:      return "resolution";
        case kWebResolution:   return "web_resolution";
        case kFpsLimit:        return "fps_limit";
        case kAntHealth:       return "ant_health";
        case kHealthStyle:     return "ant_health_style";
        case kHealthChanges:   return "health_changes";
        case kShowPing:        return "show_ping";
        case kShowFps:         return "show_fps";
        case kScreenshotFolder: return "screenshot_dir";
        case kScreenshotCursor: return "include_cursor_in_screenshots";
        case kCursorSize:      return "cursor_size";
        case kGraphicsQuality: return "graphics_quality";
        case kVisualStyle: return "visual_style";
        case kShadows: return "shadows";
        case kTerrainDetail: return "terrain_detail";
        case kLighting: return "lighting";
        case kParticles: return "particles";
        case kAntSheen: return "ant_sheen";
        case kResolutionScale: return "resolution_scale";
        case kTouchSide:       return "touch_side";
        case kZoomEnabled:     return "zoom_enabled";
        case kChatFilter:         return "chat_filter";
        case kTutorialBanner:     return "hide_tutorial_banner";
        case kInputDevice:        return "input_device";
        case kGamepadDeadzone:    return "gamepad_deadzone";
        case kGamepadSensitivity: return "gamepad_sensitivity";
        case kGamepadGlyphs:      return "gamepad_glyphs";
        case kAutoPlayPotg:       return "auto_play_potg";
        case kAttackAlerts:       return "attack_alerts";
        default:                  return "";
    }
}

void MenuSettings::select_preset(int32_t tier) noexcept {
    graphics_quality = tier;
    video = VideoControls::preset(tier);
    custom_video = false;
}

void MenuSettings::write_video(ConfigStore& store) const {
    // Preserve the base tier for mesh LOD, AA and browser backing limits.
    store.set_string("graphics_quality", graphics_quality_word(graphics_quality), false);
    store.set_string("video_custom", custom_video ? "1" : "0", false);
    store.set_string("shadows", video.shadows == 0 ? "off" : (video.shadows == 1 ? "low" : "high"), false);
    store.set_string(key(kVisualStyle), std::to_string(video.visual_style), false);
    store.set_string(key(kTerrainDetail), std::to_string(video.terrain_detail), false);
    store.set_string(key(kLighting), std::to_string(video.lighting), false);
    store.set_string(key(kParticles), std::to_string(video.particles), false);
    store.set_string(key(kAntSheen), std::to_string(video.ant_sheen), false);
    store.set_string(key(kResolutionScale), std::to_string(video.resolution_scale), false);
    store.save();
}

void MenuSettings::load(const ConfigStore& store) {
    master = store.get_int(key(kMaster), 100, 0, kMasterMax + 1);                         // (0 .. 100: the original's reader takes [min, max), so max is one more)
    weather_volume = store.get_int(key(kWeatherVolume), 50, 0, 101);                      // (0 .. 100: default 50)
    cant_go_volume = store.get_int(key(kCantGoVolume), 50, 0, 101);                       // (0 .. 100: default 50)
    mute = store.get_string(key(kMute), "off", 8) == "on";
    display_mode = DisplayMode::Borderless;
    display_mode_explicit = false;
    if (store.has(key(kDisplayMode))) {
        DisplayMode parsed = display_mode;
        if (parse_display_mode(store.get_string(key(kDisplayMode), "", 16), parsed)) {
            display_mode = parsed;
            display_mode_explicit = true;
        }
    } else if (store.has("fullscreen")) {
        display_mode = store.get_string("fullscreen", "on", 8) == "off" ? DisplayMode::Windowed : DisplayMode::Borderless;
    }
    monitor = store.get_int(key(kMonitor), 0, 0, 16);                                     // (0 .. 15: default 0)
    resolution.clear();
    if (store.has(key(kResolution))) {
        int32_t rw = 0;
        int32_t rh = 0;
        std::string why;
        if (parse_window_size(store.get_string(key(kResolution), "", 24), rw, rh, why) && rw >= 640 && rh >= 480) {
            resolution = std::to_string(rw) + "x" + std::to_string(rh);
        }
    }
    web_resolution = kDefaultWebResolution;
    if (store.has(key(kWebResolution))) {
        web_resolution = normalize_web_resolution(store.get_string(key(kWebResolution), "", 24));
    }
    fps_limit = kDefaultFpsLimit;
    if (store.has(key(kFpsLimit))) {
        int32_t parsed_fps = fps_limit;
        if (parse_fps_limit(store.get_string(key(kFpsLimit), "", 16), parsed_fps)) {
            fps_limit = parsed_fps;
        }
    }
    ant_health = health::Setting{};
    if (store.has(key(kAntHealth))) {
        health::parse(store.get_string(key(kAntHealth), "", 8), ant_health.when);          // (a word that is none of them: the default)
    } else if (store.get_string("hp_numbers", "on", 8) == "off") {
        ant_health.when = health::When::Off;                                                // (the old Hit point numbers, off: the player did not want the marks either)
    }
    health::parse(store.get_string(key(kHealthStyle), "", 8), ant_health.style);
    health_changes = store.get_string(key(kHealthChanges), "on", 8) != "off";                 // (a word that is not "off", or none: on)
    show_ping = store.get_string(key(kShowPing), "off", 8) == "on";                          // (a word that is not "on", or none: off)
    show_fps = store.get_string(key(kShowFps), "off", 8) == "on";                            // (likewise)
    screenshot_dir = store.get_string(key(kScreenshotFolder), "", 131072);
    include_cursor_in_screenshots = store.get_string(key(kScreenshotCursor), "off", 8) == "on";
    cursor_size = store.get_int(key(kCursorSize), 50, 0, 100);                                // (0 .. 99: 0 -> 18 px, 50 -> 32 px, 99 -> 64 px)
    graphics_quality = kDefaultGraphicsQuality;
    graphics_quality_explicit = false;
    if (store.has(key(kGraphicsQuality))) {
        int32_t parsed = graphics_quality;
        if (parse_graphics_quality(store.get_string(key(kGraphicsQuality), "", 16), parsed)) {
            graphics_quality = parsed;
            graphics_quality_explicit = true;
        }
    }
    select_preset(graphics_quality);
    custom_video = store.get_int("video_custom", 0, 0, 2) != 0;
    std::string raw = store.get_string("shadows", "", 8);
    for (char& c : raw) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (raw == "off" || raw == "0" || raw == "false") video.shadows = 0;
    if (raw == "low") video.shadows = 1;
    if (raw == "high") video.shadows = 2;
    if (raw == "on" || raw == "1" || raw == "true") video.shadows = std::max(1, video.shadows);
    if (video.shadows != VideoControls::preset(graphics_quality).shadows) custom_video = true;
    video.visual_style = store.get_int(key(kVisualStyle), video.visual_style, 0, 3);
    video.terrain_detail = store.get_int(key(kTerrainDetail), video.terrain_detail, 0, 3);
    video.lighting = store.get_int(key(kLighting), video.lighting, 0, 3);
    video.particles = store.get_int(key(kParticles), video.particles, 0, 3);
    video.ant_sheen = store.get_int(key(kAntSheen), video.ant_sheen, 0, 2);
    video.resolution_scale = store.get_int(key(kResolutionScale), video.resolution_scale, 0, 3);
    touch_left = store.get_int(key(kTouchSide), 0, 0, 2) == 1;
    std::string zoom_enabled_raw = store.get_string(key(kZoomEnabled), "on", 8);
    for (char& c : zoom_enabled_raw) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    zoom_enabled = zoom_enabled_raw != "off" && zoom_enabled_raw != "0" && zoom_enabled_raw != "false";
    chat_filter = ChatFilter::All;
    if (store.has(key(kChatFilter))) {
        ChatFilter parsed = chat_filter;
        if (parse_chat_filter(store.get_string(key(kChatFilter), "", 16), parsed)) {
            chat_filter = parsed;
        }
    }
    std::string hide_banner_raw = store.get_string(key(kTutorialBanner), "off", 8);
    for (char& c : hide_banner_raw) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    hide_tutorial_banner = (hide_banner_raw == "on" || hide_banner_raw == "1" || hide_banner_raw == "true");
    gamepad = GamepadSettings{};
    if (store.has(key(kInputDevice))) {
        InputDeviceMode parsed_mode = gamepad.input_mode;
        std::string parsed_dev;
        if (parse_input_device(store.get_string(key(kInputDevice), "", 160), parsed_mode, parsed_dev)) {
            gamepad.input_mode = parsed_mode;
            gamepad.preferred_device = std::move(parsed_dev);
        }
    }
    gamepad.deadzone = store.get_int(key(kGamepadDeadzone), GamepadSettings::kDefaultDeadzone,
                                     GamepadSettings::kMinDeadzone, GamepadSettings::kMaxDeadzone + 1);
    gamepad.sensitivity = store.get_int(key(kGamepadSensitivity), GamepadSettings::kDefaultSensitivity,
                                        GamepadSettings::kMinSensitivity, GamepadSettings::kMaxSensitivity + 1);
    if (store.has(key(kGamepadGlyphs))) {
        GamepadGlyphStyle parsed_glyphs = gamepad.glyphs;
        if (parse_glyph_style(store.get_string(key(kGamepadGlyphs), "", 16), parsed_glyphs)) {
            gamepad.glyphs = parsed_glyphs;
        }
    }
    std::string auto_potg_raw = store.get_string(key(kAutoPlayPotg), "on", 8);
    for (char& c : auto_potg_raw) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    auto_play_potg = auto_potg_raw != "off" && auto_potg_raw != "0" && auto_potg_raw != "false";
    std::string attack_alerts_raw = store.get_string(key(kAttackAlerts), "on", 8);
    for (char& c : attack_alerts_raw) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    attack_alerts = attack_alerts_raw != "off" && attack_alerts_raw != "0" && attack_alerts_raw != "false";
}

void MenuSettings::write(ConfigStore& store, int row_id) const {
    switch (row_id) {
        case kMaster:          store.set_int(key(kMaster), master); break;
        case kWeatherVolume:   store.set_int(key(kWeatherVolume), std::clamp<int32_t>(weather_volume, 0, 100)); break;
        case kCantGoVolume:    store.set_int(key(kCantGoVolume), std::clamp<int32_t>(cant_go_volume, 0, 100)); break;
        case kMute:            store.set_string(key(kMute), mute ? "on" : "off"); break;
        case kDisplayMode:
            store.set_string(key(kDisplayMode), display_mode_word(display_mode));
            store.set_string("fullscreen", display_mode == DisplayMode::Windowed ? "off" : "on");
            break;
        case kMonitor:         store.set_int(key(kMonitor), std::clamp<int32_t>(monitor, 0, 15)); break;
        case kResolution:
            if (!resolution.empty()) store.set_string(key(kResolution), resolution);
            break;
        case kWebResolution:
            store.set_string(key(kWebResolution), normalize_web_resolution(web_resolution));
            break;
        case kFpsLimit:
            store.set_string(key(kFpsLimit), fps_limit_word(fps_limit));
            break;
        case kAntHealth:       store.set_string(key(kAntHealth), health::word(ant_health.when)); break;
        case kHealthStyle:     store.set_string(key(kHealthStyle), health::word(ant_health.style)); break;
        case kHealthChanges:   store.set_string(key(kHealthChanges), health_changes ? "on" : "off"); break;
        case kShowPing:        store.set_string(key(kShowPing), show_ping ? "on" : "off"); break;
        case kShowFps:         store.set_string(key(kShowFps), show_fps ? "on" : "off"); break;
        case kScreenshotFolder: store.set_string(key(kScreenshotFolder), screenshot_dir); break;
        case kScreenshotCursor: store.set_string(key(kScreenshotCursor), include_cursor_in_screenshots ? "on" : "off"); break;
        case kCursorSize:      store.set_int(key(kCursorSize), cursor_size); break;
        case kGraphicsQuality:
        case kVisualStyle:
        case kTerrainDetail:
        case kLighting:
        case kParticles:
        case kAntSheen:
        case kResolutionScale:
        case kShadows: write_video(store); break;
        case kTouchSide:       store.set_int(key(kTouchSide), touch_left ? 1 : 0); break;
        case kZoomEnabled:     store.set_string(key(kZoomEnabled), zoom_enabled ? "on" : "off"); break;
        case kChatFilter:         store.set_string(key(kChatFilter), chat_filter_word(chat_filter)); break;
        case kTutorialBanner:     store.set_string(key(kTutorialBanner), hide_tutorial_banner ? "on" : "off"); break;
        case kInputDevice:        store.set_string(key(kInputDevice), format_input_device(gamepad.input_mode, gamepad.preferred_device)); break;
        case kGamepadDeadzone:    store.set_int(key(kGamepadDeadzone), std::clamp(gamepad.deadzone, GamepadSettings::kMinDeadzone, GamepadSettings::kMaxDeadzone)); break;
        case kGamepadSensitivity: store.set_int(key(kGamepadSensitivity), std::clamp(gamepad.sensitivity, GamepadSettings::kMinSensitivity, GamepadSettings::kMaxSensitivity)); break;
        case kGamepadGlyphs:      store.set_string(key(kGamepadGlyphs), glyph_style_word(gamepad.glyphs)); break;
        case kAutoPlayPotg:       store.set_string(key(kAutoPlayPotg), auto_play_potg ? "on" : "off"); break;
        case kAttackAlerts:       store.set_string(key(kAttackAlerts), attack_alerts ? "on" : "off"); break;
        default: break;
    }
}

void MenuSettings::reset_all_to_defaults(ConfigStore& store) {
    *this = MenuSettings{};
    web_resolution = kDefaultWebResolution;
    static constexpr const char* kResetKeys[] = {
        // Audio
        "master", "Music Volume", "Sound Volume", "weather_volume", "cant_go_volume", "mute",
        // Video
        "display_mode", "fullscreen", "monitor", "resolution", "web_resolution", "graphics_quality", "shadows", "video_custom",
        "visual_style", "terrain_detail", "lighting", "particles", "ant_sheen", "resolution_scale", "fps_limit", "aspect",
        // Interface
        "ant_health", "hp_numbers", "ant_health_style", "health_changes", "show_fps", "show_ping",
        "Scroll Speed", "touch_side", "zoom_enabled", "zoom", "cursor_size", "include_cursor_in_screenshots", "screenshot_dir", "chat_filter", "hide_tutorial_banner",
        "input_device", "gamepad_deadzone", "gamepad_sensitivity", "gamepad_glyphs", "auto_play_potg", "attack_alerts",
        // Game
        "Participate In Chat", "Show Quick Help at Startup",
        "Quick Chat F9", "Quick Chat F10", "Quick Chat F11", "Quick Chat F12",
    };
    for (const char* k : kResetKeys) {
        store.erase(k, false);
    }
    HotkeyMap::erase_all(store, false);
    store.save();
}

float MenuSettings::gain() const noexcept {
    if (mute) return 0.0f;
    return static_cast<float>(std::clamp<int32_t>(master, 0, kMasterMax)) / 100.0f;
}

}  // namespace ants::app::game_menu
