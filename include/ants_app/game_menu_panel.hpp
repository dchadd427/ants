#pragma once

// The settings menu of the desktop game (docs/GAME_MENU.md): a panel that the game draws over the match, from the ONE table of rows that the browser's page draws its own panel from (game_menu.hpp). Esc with
// nothing to cancel, Ctrl+O and the HUD's Options button open it; Resume, Esc and a click on the dimmed picture close it. It has the same sections (Sound, Video, Interface, Controls, Game) and the same
// rows, rendered in frosted dark-glass 3D UI style in 3D mode and plain clay/steel rectangles in 2D Classic mode, in units of whole device pixels. The panel only asks (GameMenuHost): the values live where
// they always did, and nothing here reaches the simulation, the network or a recording. It has no window and no SDL, so that a test can run it with a renderer that records what is drawn.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ants_app/game_menu.hpp"
#include "ants_app/hotkeys.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"

namespace ants::app {

/// What the panel asks of the game (the Application implements it): the value of a row or a fact (game_menu_get), a change, an act, and whether the window is full screen
class GameMenuHost {
public:
    virtual ~GameMenuHost() = default;
    virtual int get(int what) = 0;                                     // a row's value or a game_menu::Fact; -1 for what is not the game's
    virtual bool set(int id, int value, bool save) = 0;                // a change of a row; `save` false: heard now, written at the release (a slider that is dragged)
    virtual bool act(int action) = 0;                                  // a game_menu::Action: Leave game or the window's fullscreen
    virtual bool fullscreen() = 0;                                     // the window is full screen now
    virtual std::string version() = 0;                                 // the game's version, for the Version row
    virtual std::vector<std::string> choices(int id) { (void)id; return {}; }  // dynamic labels for Kind::Cycle rows (e.g. kResolution)
    virtual bool enabled(int id) { (void)id; return true; }            // false dims and disables a row (e.g. kResolution in Borderless)
    /// Customizable 11-action keyboard hotkeys (defaulted so minimal test hosts compile unchanged)
    virtual std::string hotkey_get(int id) {
        const HotkeyMeta* meta = hotkey_meta_by_id(id);
        return meta != nullptr ? std::string(meta->default_chord) : std::string();
    }
    virtual int hotkey_set(int id, const std::string& chord, std::string* swapped_label = nullptr) {
        (void)id; (void)chord; (void)swapped_label;
        return 0;
    }
    virtual bool hotkey_reset(int id) { (void)id; return false; }
    virtual bool hotkey_reset_all() { return act(game_menu::kActResetHotkeys); }
};

/// The panel's size and place: a unit is `f` canvas pixels. The panel is 720 x 484 units in the middle of the picture; a unit is the
/// largest whole number of device pixels that lets it fit, at least one. A picture too small for one device pixel to the unit shrinks the panel to it.
struct GameMenuScale {
    double f{1.0};
    int32_t x{0};            // the panel's top left corner in the picture
    int32_t y{0};
    int32_t px(int32_t unit) const noexcept;              // a unit coordinate across, as a canvas pixel (the panel's corner added)
    int32_t py(int32_t unit) const noexcept;
    LayoutRect rect(int32_t ux, int32_t uy, int32_t uw, int32_t uh) const noexcept;       // neighbors share an edge
};
inline constexpr int32_t kMenuPanelW = 720;
inline constexpr int32_t kMenuPanelH = 484;
GameMenuScale game_menu_scale(int32_t picture_w, int32_t picture_h, double output) noexcept;

class GameMenuPanel {
public:
    /// What the panel draws and tests: one place of the panel's picture that does something
    enum class Part : uint8_t {
        Tab, Word, Slider, Button, Dropdown, DropdownItem,
        Resume, Leave, RestartLesson, RestartTutorial, Stay, Go, Close,
        HotkeyBind, HotkeyReset, ResetHotkeys,
        ResetAll, ResetAllCancel, ResetAllConfirm
    };
    struct Item {
        Part part{Part::Tab};
        LayoutRect rect;                  // canvas pixels (the track for a slider)
        int row{-1};                      // the row's id (game_menu::RowId) or the section's number for a tab
        int word{0};                      // a Word's index in the row's words, or a DropdownItem's choice index
    };

    explicit GameMenuPanel(GameMenuHost& host) : host_(host) {}

    /// The panel opens on its first section; `watching`: a recording (no Game section, no seat). It closes itself with `on_close`
    void open(bool watching);
    void close();
    bool is_open() const noexcept { return open_; }
    void set_on_close(std::function<void()> cb) { on_close_ = std::move(cb); }
    /// Frosted dark-glass 3D UI theme (matching StartMenu3D / MapSelect3D / Hud3D / Scorecard3D); false keeps the classic 2D panel
    void set_style_3d(bool enabled) noexcept { style_3d_ = enabled; }
    bool style_3d() const noexcept { return style_3d_; }
    /// True when opened from the Start Menu (hides in-match Leave game action and shows a Done footer)
    void set_from_start_menu(bool from_start) noexcept { from_start_menu_ = from_start; }
    bool from_start_menu() const noexcept { return from_start_menu_; }

    /// The picture that the panel lies in and how many device pixels a canvas pixel is (every call of render and every pointer event uses it)
    void set_picture(int32_t w, int32_t h, double output);

    // The input, in the picture's pixels. Every one returns true: the panel is modal and takes everything
    bool on_mouse_down(int32_t x, int32_t y, uint8_t button);
    bool on_mouse_up(int32_t x, int32_t y, uint8_t button);
    bool on_mouse_move(int32_t x, int32_t y);
    bool on_wheel(int32_t dy);                                          // a notch up is positive
    bool on_key(int32_t key, bool repeat, uint16_t mod = 0);            // an SDL key code (+ optional SDL_Keymod for hotkey capture)
    void cancel_press();                                                // the window lost the pointer: a slider's drag ends where it is, nothing is pressed

    /// Draws the panel (nothing when it is closed): the dim, the panel, the section's rows, the footer and, when it is up, the question of Leave game.
    void render(IRenderer& renderer, uint32_t now_ms);

    // What a test reads
    int tab() const noexcept { return tab_; }
    int scroll() const noexcept { return scroll_; }
    bool asking() const noexcept { return asking_; }
    bool asking_reset_all() const noexcept { return asking_reset_all_; }
    int capturing_hotkey() const noexcept { return capturing_hotkey_; }
    const std::string& hotkey_notice() const noexcept { return hotkey_notice_; }
    int open_dropdown_row() const noexcept { return dropdown_row_; }
    int dropdown_scroll() const noexcept { return dropdown_scroll_; }
    int dropdown_highlight() const noexcept { return dropdown_highlight_; }
    LayoutRect dropdown_list_rect() const noexcept { return dropdown_list_rect_; }
    std::vector<Item> items();                                          // the places that do something, as the last layout put them
    const GameMenuScale& scale() const noexcept { return scale_; }
    LayoutRect panel_rect() const noexcept { return scale_.rect(0, 0, kMenuPanelW, kMenuPanelH); }

private:
    void build_sections();
    void select_tab(int index);
    void close_dropdown() noexcept;
    void clamp_dropdown_scroll() noexcept;
    /// Walks the panel once: collects the places that do something (`items`) and, when there is a renderer, draws them. One walk for both, so that what is drawn is what is clicked
    void paint(IRenderer* renderer, std::vector<Item>* items);
    void paint_3d(IRenderer* renderer, std::vector<Item>* items);
    int32_t paint_controls_section_2d(IRenderer* renderer, const IRenderer* metrics,
                                      const LayoutRect& pane, bool hover_blocked,
                                      std::vector<Item>* items);
    int32_t paint_controls_section_3d(IRenderer* renderer, const IRenderer* metrics,
                                      const LayoutRect& pane, bool hover_blocked,
                                      std::vector<Item>* items);
    int32_t paint_reset_all_row_2d(IRenderer* renderer, const IRenderer* metrics,
                                   const LayoutRect& pane, int32_t y, bool hover_blocked,
                                   std::vector<Item>* items);
    int32_t paint_reset_all_row_3d(IRenderer* renderer, const IRenderer* metrics,
                                   const LayoutRect& pane, int32_t y, bool hover_blocked,
                                   std::vector<Item>* items);
    void paint_reset_all_modal_2d(IRenderer* renderer, const IRenderer* metrics,
                                  std::vector<Item>* items);
    void paint_reset_all_modal_3d(IRenderer* renderer, const IRenderer* metrics,
                                  std::vector<Item>* items);
    bool handle_hotkey_capture_key(int32_t key, bool repeat, uint16_t mod);
    void cancel_hotkey_capture() noexcept;
    void fire_controls_or_reset(const Item& item);
    void clamp_scroll();
    int item_at(const std::vector<Item>& items, int32_t x, int32_t y) const;
    void fire(const Item& item);
    void slide_to(const Item& item, int32_t x, bool save);
    void ask_leave();

    GameMenuHost& host_;
    std::function<void()> on_close_;
    bool open_{false};
    bool watching_{false};
    bool style_3d_{false};
    bool from_start_menu_{false};
    std::vector<game_menu::SectionInfo> sections_;
    int tab_{0};
    int scroll_{0};                        // units
    bool asking_{false};                   // the question of Leave game is up
    int ask_kind_{0};
    bool asking_reset_all_{false};         // Master Reset All Settings confirmation card is up
    int capturing_hotkey_{-1};             // action id (0..10) currently waiting for a key chord, or -1
    std::string hotkey_notice_;            // inline status text on Controls tab (bound / swapped / reserved)
    bool hotkey_notice_error_{false};      // true -> warning accent; false -> info/success accent
    int dropdown_row_{-1};                 // open Kind::Cycle row id (-1 when closed)
    int dropdown_scroll_{0};               // scroll offset inside open dropdown list, in units
    int dropdown_highlight_{-1};           // keyboard/hover highlighted choice index inside open dropdown
    int dropdown_content_h_{0};            // total options height of open dropdown, in units
    int dropdown_view_h_{0};               // visible height of open dropdown list, in units
    bool dropdown_snap_visible_{false};    // scroll open dropdown so dropdown_highlight_ is visible on next walk
    LayoutRect dropdown_list_rect_{};      // canvas-pixel bounds of the open floating dropdown popup
    int32_t picture_w_{960};
    int32_t picture_h_{540};
    double output_{1.0};
    GameMenuScale scale_{};
    int32_t pointer_x_{-1000};
    int32_t pointer_y_{-1000};
    Item pressed_{};
    bool pressing_{false};
    bool dragging_{false};
    int32_t drag_value_{0};
    int content_h_{0};                     // the section's rows, in units: what the last walk found
    const IRenderer* metrics_{nullptr};    // what measures the text when there is nothing to draw on (the last renderer)
    bool outside_press_{false};            // a press that began on the dim: a release on the dim closes the panel
};

}  // namespace ants::app
