#include "ants_app/hotkeys.hpp"

#include "ants_app/config_store.hpp"

#include <cctype>
#include <string_view>

#include <SDL3/SDL.h>

namespace ants::app {

namespace {

struct KeyNameEntry {
    int32_t sym;
    const char* name;
};

constexpr std::array<KeyNameEntry, 74> kAllowedKeys = {{
    {SDLK_A, "A"}, {SDLK_B, "B"}, {SDLK_C, "C"}, {SDLK_D, "D"}, {SDLK_E, "E"},
    {SDLK_F, "F"}, {SDLK_G, "G"}, {SDLK_H, "H"}, {SDLK_I, "I"}, {SDLK_J, "J"},
    {SDLK_K, "K"}, {SDLK_L, "L"}, {SDLK_M, "M"}, {SDLK_N, "N"}, {SDLK_O, "O"},
    {SDLK_P, "P"}, {SDLK_Q, "Q"}, {SDLK_R, "R"}, {SDLK_S, "S"}, {SDLK_T, "T"},
    {SDLK_U, "U"}, {SDLK_V, "V"}, {SDLK_W, "W"}, {SDLK_X, "X"}, {SDLK_Y, "Y"},
    {SDLK_Z, "Z"},
    {SDLK_0, "0"}, {SDLK_1, "1"}, {SDLK_2, "2"}, {SDLK_3, "3"}, {SDLK_4, "4"},
    {SDLK_5, "5"}, {SDLK_6, "6"}, {SDLK_7, "7"}, {SDLK_8, "8"}, {SDLK_9, "9"},
    {SDLK_F1, "F1"}, {SDLK_F2, "F2"}, {SDLK_F3, "F3"}, {SDLK_F4, "F4"},
    {SDLK_F5, "F5"}, {SDLK_F6, "F6"}, {SDLK_F7, "F7"}, {SDLK_F8, "F8"},
    {SDLK_F9, "F9"}, {SDLK_F10, "F10"}, {SDLK_F11, "F11"}, {SDLK_F12, "F12"},
    {SDLK_SPACE, "Space"},
    {SDLK_TAB, "Tab"},
    {SDLK_GRAVE, "Backquote"},
    {SDLK_MINUS, "Minus"},
    {SDLK_EQUALS, "Equal"},
    {SDLK_LEFTBRACKET, "BracketLeft"},
    {SDLK_RIGHTBRACKET, "BracketRight"},
    {SDLK_BACKSLASH, "Backslash"},
    {SDLK_SEMICOLON, "Semicolon"},
    {SDLK_APOSTROPHE, "Quote"},
    {SDLK_COMMA, "Comma"},
    {SDLK_PERIOD, "Period"},
    {SDLK_SLASH, "Slash"},
    {SDLK_INSERT, "Insert"},
    {SDLK_DELETE, "Delete"},
    {SDLK_HOME, "Home"},
    {SDLK_END, "End"},
    {SDLK_PAGEUP, "PageUp"},
    {SDLK_PAGEDOWN, "PageDown"},
    {SDLK_UP, "Up"},
    {SDLK_DOWN, "Down"},
    {SDLK_LEFT, "Left"},
    {SDLK_RIGHT, "Right"},
    {kHotkeyMouseMiddle, "Mouse3"},
    {kHotkeyMouse4, "Mouse4"},
    {kHotkeyMouse5, "Mouse5"},
}};

constexpr std::array<HotkeyMeta, kHotkeyActionCount> kCatalog = {{
    {HotkeyAction::SelectAll,    "hotkey_select_all",    "Select all ants",        "Ctrl+A", true},
    {HotkeyAction::HomeHill,     "hotkey_home_hill",     "Home anthill",           "Ctrl+H", true},
    {HotkeyAction::NextAnt,      "hotkey_next_ant",      "Next ant",               "Ctrl+N", true},
    {HotkeyAction::PrevAnt,      "hotkey_prev_ant",      "Previous ant",           "Ctrl+P", true},
    {HotkeyAction::Stop,         "hotkey_stop",          "Stop ants",              "Ctrl+S", true},
    {HotkeyAction::HealthMarks,  "hotkey_health_marks",  "Health marks",           "Ctrl+L", false},
    {HotkeyAction::QuickPing,    "hotkey_quick_ping",    "Quick tactical ping",    "G",      true},
    {HotkeyAction::OpenSettings, "hotkey_open_settings", "Open settings",          "Ctrl+O", false},
    {HotkeyAction::QuitDialog,   "hotkey_quit_dialog",   "Quit / Leave dialog",    "Ctrl+Q", false},
    {HotkeyAction::VoteWait,        "hotkey_vote_wait",     "Vote: Wait for player",  "F2",     true},
    {HotkeyAction::VoteContinue,    "hotkey_vote_continue", "Vote: Continue match",   "F3",     true},
    {HotkeyAction::JumpAttackAlert, "hotkey_jump_alert",    "Jump to attack alert",   "Space",  true},
}};

constexpr std::array<HotkeyChord, kHotkeyActionCount> kDefaultChords = {{
    {SDLK_A,     true,  false, false},  // SelectAll
    {SDLK_H,     true,  false, false},  // HomeHill
    {SDLK_N,     true,  false, false},  // NextAnt
    {SDLK_P,     true,  false, false},  // PrevAnt
    {SDLK_S,     true,  false, false},  // Stop
    {SDLK_L,     true,  false, false},  // HealthMarks
    {SDLK_G,     false, false, false},  // QuickPing
    {SDLK_O,     true,  false, false},  // OpenSettings
    {SDLK_Q,     true,  false, false},  // QuitDialog
    {SDLK_F2,    false, false, false},  // VoteWait
    {SDLK_F3,    false, false, false},  // VoteContinue
    {SDLK_SPACE, false, false, false},  // JumpAttackAlert
}};

int32_t normalize_sym(int32_t sym) noexcept {
    if (sym >= 'A' && sym <= 'Z') {
        return sym - 'A' + 'a';
    }
    return sym;
}

const char* key_name_for_sym(int32_t sym) noexcept {
    const int32_t norm = normalize_sym(sym);
    for (const KeyNameEntry& e : kAllowedKeys) {
        if (e.sym == norm) return e.name;
    }
    return nullptr;
}

bool iequals_sv(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string_view trim_sv(std::string_view s) noexcept {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

int32_t sym_for_key_name(std::string_view token) noexcept {
    for (const KeyNameEntry& e : kAllowedKeys) {
        if (iequals_sv(token, e.name)) return e.sym;
    }
    if (iequals_sv(token, "middleclick") || iequals_sv(token, "mousemiddle") || iequals_sv(token, "m3")) {
        return kHotkeyMouseMiddle;
    }
    if (iequals_sv(token, "mouseback") || iequals_sv(token, "mousex1") || iequals_sv(token, "m4")) {
        return kHotkeyMouse4;
    }
    if (iequals_sv(token, "mouseforward") || iequals_sv(token, "mousex2") || iequals_sv(token, "m5")) {
        return kHotkeyMouse5;
    }
    return 0;
}

void put_json_string(std::string& out, const char* text) {
    out += '"';
    for (const char* p = text; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            out += ' ';
        } else {
            out += static_cast<char>(c);
        }
    }
    out += '"';
}

}  // namespace

const std::array<HotkeyMeta, kHotkeyActionCount>& hotkey_catalog() noexcept {
    return kCatalog;
}

const HotkeyMeta* hotkey_meta(HotkeyAction action) noexcept {
    const size_t idx = static_cast<size_t>(action);
    return idx < kHotkeyActionCount ? &kCatalog[idx] : nullptr;
}

const HotkeyMeta* hotkey_meta_by_id(int action_id) noexcept {
    if (action_id < 0 || static_cast<size_t>(action_id) >= kHotkeyActionCount) return nullptr;
    return &kCatalog[static_cast<size_t>(action_id)];
}

bool is_modifier_keycode(int32_t sdl_sym) noexcept {
    switch (sdl_sym) {
        case SDLK_LCTRL:
        case SDLK_RCTRL:
        case SDLK_LALT:
        case SDLK_RALT:
        case SDLK_LSHIFT:
        case SDLK_RSHIFT:
        case SDLK_LGUI:
        case SDLK_RGUI:
            return true;
        default:
            return false;
    }
}

bool is_allowed_hotkey_chord(const HotkeyChord& chord) noexcept {
    const int32_t sym = normalize_sym(chord.key);
    if (key_name_for_sym(sym) == nullptr) return false;
    // Reject OS window-close chord Alt+F4 (Escape, Enter, Backspace, PrintScreen, and bare modifiers are already excluded above).
    if (chord.alt && sym == SDLK_F4) return false;
    // Ctrl+1 .. Ctrl+4 are the fixed emote keys of the selected ants (Issue #422): wave, cheer, class taunt, dance
    const SDL_Keycode ksym = static_cast<SDL_Keycode>(sym);
    if (chord.ctrl && !chord.alt && !chord.shift && ((ksym >= SDLK_1 && ksym <= SDLK_4) || (ksym >= SDLK_KP_1 && ksym <= SDLK_KP_4))) return false;
    return true;
}

HotkeyChord hotkey_chord_from_sdl(int32_t sdl_sym, uint16_t sdl_mod) noexcept {
    const int32_t norm = normalize_sym(sdl_sym);
    const HotkeyChord candidate{
        norm,
        ((sdl_mod & SDL_KMOD_CTRL) != 0) || ((sdl_mod & SDL_KMOD_GUI) != 0),
        (sdl_mod & SDL_KMOD_ALT) != 0,
        (sdl_mod & SDL_KMOD_SHIFT) != 0
    };
    if (!is_allowed_hotkey_chord(candidate)) return HotkeyChord{};
    return candidate;
}

int32_t hotkey_keycode_for_mouse_button(uint8_t sdl_button) noexcept {
    switch (sdl_button) {
        case SDL_BUTTON_MIDDLE: return kHotkeyMouseMiddle;
        case SDL_BUTTON_X1:     return kHotkeyMouse4;
        case SDL_BUTTON_X2:     return kHotkeyMouse5;
        default:                return 0;
    }
}

HotkeyChord hotkey_chord_from_sdl_mouse(uint8_t sdl_button, uint16_t sdl_mod) noexcept {
    const int32_t sym = hotkey_keycode_for_mouse_button(sdl_button);
    if (sym == 0) return HotkeyChord{};
    return hotkey_chord_from_sdl(sym, sdl_mod);
}

std::string format_hotkey_chord(const HotkeyChord& chord) {
    const char* name = key_name_for_sym(chord.key);
    if (name == nullptr || !is_allowed_hotkey_chord(chord)) return {};
    std::string out;
    if (chord.ctrl) out += "Ctrl+";
    if (chord.alt) out += "Alt+";
    if (chord.shift) out += "Shift+";
    out += name;
    return out;
}

bool parse_hotkey_chord(const std::string& text, HotkeyChord& out) noexcept {
    const std::string_view sv = trim_sv(text);
    if (sv.empty()) return false;

    HotkeyChord parsed{};
    bool saw_key = false;
    size_t pos = 0;
    while (pos <= sv.size()) {
        size_t plus = sv.find('+', pos);
        if (plus == std::string_view::npos) plus = sv.size();
        const std::string_view tok = trim_sv(sv.substr(pos, plus - pos));
        if (tok.empty()) return false;
        if (iequals_sv(tok, "ctrl") || iequals_sv(tok, "control") ||
            iequals_sv(tok, "cmd") || iequals_sv(tok, "command") || iequals_sv(tok, "meta")) {
            if (saw_key) return false;
            parsed.ctrl = true;
        } else if (iequals_sv(tok, "alt") || iequals_sv(tok, "option")) {
            if (saw_key) return false;
            parsed.alt = true;
        } else if (iequals_sv(tok, "shift")) {
            if (saw_key) return false;
            parsed.shift = true;
        } else {
            if (saw_key) return false;
            const int32_t sym = sym_for_key_name(tok);
            if (sym == 0) return false;
            parsed.key = sym;
            saw_key = true;
        }
        if (plus == sv.size()) break;
        pos = plus + 1;
    }

    if (!saw_key || !is_allowed_hotkey_chord(parsed)) return false;
    out = parsed;
    return true;
}

HotkeyMap::HotkeyMap() noexcept : bindings_(kDefaultChords) {}

HotkeyChord HotkeyMap::default_chord(HotkeyAction action) noexcept {
    const size_t idx = static_cast<size_t>(action);
    return idx < kHotkeyActionCount ? kDefaultChords[idx] : HotkeyChord{};
}

const HotkeyChord& HotkeyMap::get(HotkeyAction action) const noexcept {
    static constexpr HotkeyChord kEmpty{};
    const size_t idx = static_cast<size_t>(action);
    return idx < kHotkeyActionCount ? bindings_[idx] : kEmpty;
}

std::string HotkeyMap::formatted(HotkeyAction action) const {
    return format_hotkey_chord(get(action));
}

bool HotkeyMap::is_modified(HotkeyAction action) const noexcept {
    const size_t idx = static_cast<size_t>(action);
    return idx < kHotkeyActionCount && bindings_[idx] != kDefaultChords[idx];
}

bool HotkeyMap::any_modified() const noexcept {
    for (size_t i = 0; i < kHotkeyActionCount; ++i) {
        if (bindings_[i] != kDefaultChords[i]) return true;
    }
    return false;
}

bool HotkeyMap::matches(HotkeyAction action, int32_t sdl_sym, uint16_t sdl_mod) const noexcept {
    const size_t idx = static_cast<size_t>(action);
    if (idx >= kHotkeyActionCount) return false;
    const HotkeyChord pressed = hotkey_chord_from_sdl(sdl_sym, sdl_mod);
    return pressed.valid() && bindings_[idx] == pressed;
}

HotkeyBindResult HotkeyMap::set(HotkeyAction action, const HotkeyChord& chord) noexcept {
    const size_t idx = static_cast<size_t>(action);
    if (idx >= kHotkeyActionCount) return {};
    HotkeyChord normalized = chord;
    normalized.key = normalize_sym(normalized.key);
    if (!is_allowed_hotkey_chord(normalized)) return {};
    if (bindings_[idx] == normalized) {
        return {HotkeyBindStatus::Bound, HotkeyAction::Count};
    }
    for (size_t j = 0; j < kHotkeyActionCount; ++j) {
        if (j != idx && bindings_[j] == normalized) {
            bindings_[j] = bindings_[idx];
            bindings_[idx] = normalized;
            return {HotkeyBindStatus::Swapped, static_cast<HotkeyAction>(j)};
        }
    }
    bindings_[idx] = normalized;
    return {HotkeyBindStatus::Bound, HotkeyAction::Count};
}

HotkeyBindResult HotkeyMap::set_from_string(HotkeyAction action, const std::string& chord_text) noexcept {
    HotkeyChord parsed{};
    if (!parse_hotkey_chord(chord_text, parsed)) return {};
    return set(action, parsed);
}

HotkeyBindResult HotkeyMap::reset_one(HotkeyAction action) noexcept {
    const size_t idx = static_cast<size_t>(action);
    if (idx >= kHotkeyActionCount) return {};
    return set(action, kDefaultChords[idx]);
}

void HotkeyMap::reset_all() noexcept {
    bindings_ = kDefaultChords;
}

void HotkeyMap::load(const ConfigStore& store) {
    reset_all();
    for (size_t i = 0; i < kHotkeyActionCount; ++i) {
        const HotkeyMeta& meta = kCatalog[i];
        if (!store.has(meta.ini_key)) continue;
        HotkeyChord parsed{};
        if (parse_hotkey_chord(store.get_string(meta.ini_key, "", 48), parsed)) {
            set(meta.action, parsed);
        }
    }
}

void HotkeyMap::save(ConfigStore& store) const {
    for (size_t i = 0; i < kHotkeyActionCount; ++i) {
        const HotkeyMeta& meta = kCatalog[i];
        if (bindings_[i] != kDefaultChords[i]) {
            store.set_string(meta.ini_key, format_hotkey_chord(bindings_[i]), false);
        } else {
            store.erase(meta.ini_key, false);
        }
    }
    store.save();
}

void HotkeyMap::erase_all(ConfigStore& store, bool save_now) {
    for (size_t i = 0; i < kHotkeyActionCount; ++i) {
        store.erase(kCatalog[i].ini_key, false);
    }
    if (save_now) store.save();
}

void HotkeyMap::append_json(std::string& out) const {
    out += '[';
    for (size_t i = 0; i < kHotkeyActionCount; ++i) {
        if (i > 0) out += ',';
        const HotkeyMeta& meta = kCatalog[i];
        const std::string active = format_hotkey_chord(bindings_[i]);
        out += "{\"id\":" + std::to_string(i) + ",\"key\":";
        put_json_string(out, meta.ini_key);
        out += ",\"label\":";
        put_json_string(out, meta.label);
        out += ",\"chord\":";
        put_json_string(out, active.c_str());
        out += ",\"def\":";
        put_json_string(out, meta.default_chord);
        out += std::string(",\"playOnly\":") + (meta.play_only ? "1}" : "0}");
    }
    out += ']';
}

const HotkeyMap& HotkeyMap::defaults() noexcept {
    static const HotkeyMap kDefaults{};
    return kDefaults;
}

}  // namespace ants::app
