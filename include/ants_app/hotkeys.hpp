#pragma once

// Customizable keyboard hotkeys (rebindable match/UI actions, shared 1-to-1 with settings.ini,
// Desktop Settings -> Controls, Electron Lobby, and Web /play). Zero simulation impact: binds live
// strictly in the app/HUD layer and preserve 100% 1998 default bindings out of the box.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace ants::app {

class ConfigStore;

/// Rebindable keyboard actions (exact shared contract across C++, Electron, and Web).
enum class HotkeyAction : uint8_t {
    SelectAll = 0,       // hotkey_select_all    (Ctrl+A, playOnly)
    HomeHill = 1,        // hotkey_home_hill     (Ctrl+H, playOnly)
    NextAnt = 2,         // hotkey_next_ant      (Ctrl+N, playOnly)
    PrevAnt = 3,         // hotkey_prev_ant      (Ctrl+P, playOnly)
    Stop = 4,            // hotkey_stop          (Ctrl+S, playOnly)
    HealthMarks = 5,     // hotkey_health_marks  (Ctrl+L, !playOnly)
    QuickPing = 6,       // hotkey_quick_ping    (G,      playOnly)
    OpenSettings = 7,    // hotkey_open_settings (Ctrl+O, !playOnly)
    QuitDialog = 8,      // hotkey_quit_dialog   (Ctrl+Q, !playOnly)
    VoteWait = 9,        // hotkey_vote_wait     (F2,     playOnly)
    VoteContinue = 10,   // hotkey_vote_continue (F3,     playOnly)
    JumpAttackAlert = 11,// hotkey_jump_alert    (Space,  playOnly)
    Screenshot = 12,     // hotkey_screenshot    (F12)
    Count = 13
};

inline constexpr size_t kHotkeyActionCount = static_cast<size_t>(HotkeyAction::Count);

/// Synthetic non-SDL keycodes representing rebindable auxiliary mouse buttons (`Mouse3`/`Mouse4`/`Mouse5`).
/// Left and Right mouse buttons remain reserved for core RTS selection/ordering and UI buttons.
inline constexpr int32_t kHotkeyMouseMiddle = -1003; // SDL_BUTTON_MIDDLE (Mouse3)
inline constexpr int32_t kHotkeyMouse4      = -1004; // SDL_BUTTON_X1     (Mouse4 / Back)
inline constexpr int32_t kHotkeyMouse5      = -1005; // SDL_BUTTON_X2     (Mouse5 / Forward)

/// Static catalog entry describing a single rebindable action.
struct HotkeyMeta {
    HotkeyAction action{HotkeyAction::SelectAll};
    const char* ini_key{""};
    const char* label{""};
    const char* default_chord{""};
    bool play_only{false};
};

/// Canonical key chord: SDL_Keycode value + normalized modifiers (Cmd/Meta unified with Ctrl).
struct HotkeyChord {
    int32_t key{0};
    bool ctrl{false};
    bool alt{false};
    bool shift{false};

    bool valid() const noexcept { return key != 0; }
    bool operator==(const HotkeyChord& o) const noexcept {
        return key == o.key && ctrl == o.ctrl && alt == o.alt && shift == o.shift;
    }
    bool operator!=(const HotkeyChord& o) const noexcept { return !(*this == o); }
};

enum class HotkeyBindStatus : uint8_t {
    Invalid = 0,
    Bound = 1,
    Swapped = 2
};

struct HotkeyBindResult {
    HotkeyBindStatus status{HotkeyBindStatus::Invalid};
    HotkeyAction swapped_with{HotkeyAction::Count};
};

/// Static metadata catalog for all rebindable actions.
const std::array<HotkeyMeta, kHotkeyActionCount>& hotkey_catalog() noexcept;
const HotkeyMeta* hotkey_meta(HotkeyAction action) noexcept;
const HotkeyMeta* hotkey_meta_by_id(int action_id) noexcept;

/// True when `chord` uses an allowed base key and is not a reserved OS/menu chord.
bool is_allowed_hotkey_chord(const HotkeyChord& chord) noexcept;

/// Converts an SDL_Keycode + SDL_Keymod pair into a normalized HotkeyChord (unifying SDL_KMOD_GUI -> ctrl).
/// Returns an invalid chord (key == 0) if the key or combination is reserved or unsupported.
HotkeyChord hotkey_chord_from_sdl(int32_t sdl_sym, uint16_t sdl_mod) noexcept;

/// Maps an SDL mouse button (SDL_BUTTON_MIDDLE / SDL_BUTTON_X1 / SDL_BUTTON_X2) to its synthetic hotkey keycode, or 0.
int32_t hotkey_keycode_for_mouse_button(uint8_t sdl_button) noexcept;

/// Converts an SDL auxiliary mouse button + SDL_Keymod pair into a normalized HotkeyChord (invalid for Left/Right).
HotkeyChord hotkey_chord_from_sdl_mouse(uint8_t sdl_button, uint16_t sdl_mod) noexcept;

/// True when `sdl_sym` is a standalone modifier key (Ctrl, Alt, Shift, GUI) that should be ignored while waiting for a chord.
bool is_modifier_keycode(int32_t sdl_sym) noexcept;

/// Formats a chord in canonical `[Ctrl+][Alt+][Shift+]<Key>` form (empty string if invalid).
std::string format_hotkey_chord(const HotkeyChord& chord);

/// Parses canonical or case-insensitive `[Ctrl+][Alt+][Shift+]<Key>` text into `out`.
/// Also accepts Cmd/Command/Meta as Ctrl and Option as Alt. Leaves `out` unchanged on failure.
bool parse_hotkey_chord(const std::string& text, HotkeyChord& out) noexcept;

/// Active keybinding map with duplicate-swap conflict resolution and ConfigStore persistence.
class HotkeyMap {
public:
    HotkeyMap() noexcept;

    static HotkeyChord default_chord(HotkeyAction action) noexcept;

    const HotkeyChord& get(HotkeyAction action) const noexcept;
    std::string formatted(HotkeyAction action) const;
    bool is_modified(HotkeyAction action) const noexcept;
    bool any_modified() const noexcept;

    /// True when the pressed SDL key + modifier state matches `action`'s active binding.
    bool matches(HotkeyAction action, int32_t sdl_sym, uint16_t sdl_mod) const noexcept;

    /// Rebinds `action` to `chord`. Swaps with any action currently holding `chord` so no binding is dropped.
    HotkeyBindResult set(HotkeyAction action, const HotkeyChord& chord) noexcept;
    HotkeyBindResult set_from_string(HotkeyAction action, const std::string& chord_text) noexcept;

    /// Resets a single action to its factory default (swapping if another action currently holds that default).
    HotkeyBindResult reset_one(HotkeyAction action) noexcept;

    /// Resets all actions to their factory defaults.
    void reset_all() noexcept;

    /// Loads `hotkey_*` entries from `store` on top of factory defaults, keeping all chords unique and valid.
    void load(const ConfigStore& store);

    /// Persists modified bindings to `store` and erases entries matching factory defaults, saving once.
    void save(ConfigStore& store) const;

    /// Erases all `hotkey_*` keys from `store` (used by Master Reset; saves once if `save_now` is true).
    static void erase_all(ConfigStore& store, bool save_now = true);

    /// Appends a JSON array of all actions: [{"id":0,"key":"...","label":"...","chord":"...","def":"...","playOnly":1},...]
    void append_json(std::string& out) const;

    /// Shared immutable default instance for null-safe fallbacks in standalone HUD/Tutorial unit tests.
    static const HotkeyMap& defaults() noexcept;

private:
    std::array<HotkeyChord, kHotkeyActionCount> bindings_{};
};

}  // namespace ants::app
