#pragma once

// Modern 3D Branded "ants!" Start Menu (active exclusively in 3D view).
// Renders over the live real-time 3D perspective fly-over backdrop (MenuBackdrop3D) + reimagined 3D ants_logo.png
// (strictly "ants!", zero 1998 bitmap reuse, zero publisher trademark, zero subtitle) with a sleek dark-glass
// left-third button stack (Single Player primary emerald, Host Online, Join with Code, Options, Quit, plus
// optional Rejoin offer) and frosted dark-glass sub-panels wrapping StartMenu's model without altering classic
// 2D StartMenu geometry or breaking test_start_menu / test_wide_pages.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#if defined(__has_include)
  #if __has_include(<SDL.h>)
    #include <SDL.h>
  #elif __has_include(<SDL2/SDL.h>)
    #include <SDL2/SDL.h>
  #endif
#else
  #include <SDL2/SDL.h>
#endif

#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/start_menu.hpp"
#include "ants_app/ui_transition.hpp"

namespace ants::app::ui_3d {

inline constexpr const char* kAntsLogoAsset = "assets/ui_3d/ants_logo.png";
inline constexpr const char* kBtnPrimaryIdleAsset = "assets/ui_3d/btn_primary_idle.png";
inline constexpr const char* kBtnPrimaryHoverAsset = "assets/ui_3d/btn_primary_hover.png";
inline constexpr const char* kBtnSecondaryIdleAsset = "assets/ui_3d/btn_secondary_idle.png";
inline constexpr const char* kBtnSecondaryHoverAsset = "assets/ui_3d/btn_secondary_hover.png";
inline constexpr const char* kBtnRejoinIdleAsset = "assets/ui_3d/btn_rejoin_idle.png";
inline constexpr const char* kBtnIconsAsset = "assets/ui_3d/btn_icons.png";
inline constexpr int32_t kBtnIconSlotSize = 64;

/// High-level action emitted by StartMenu3D for Application to handle.
enum class StartMenuAction : uint8_t {
    None = 0,
    EnterSingleMapSelect,
    OpenOptions,
    Quit,
};

/// Main-panel button identifiers in the 3D Start Menu stack.
enum class MainButtonId : uint8_t {
    Rejoin = 0,
    SinglePlayer,
    HostOnline,
    JoinWithCode,
    Options,
    Quit,
    Count
};

/// Maps a Start Menu button id to its 64x64 horizontal slot index in assets/ui_3d/btn_icons.png.
inline constexpr int32_t main_button_icon_slot(MainButtonId id) noexcept {
    switch (id) {
        case MainButtonId::SinglePlayer: return 0;
        case MainButtonId::HostOnline:   return 1;
        case MainButtonId::JoinWithCode: return 2;
        case MainButtonId::Options:      return 3;
        case MainButtonId::Quit:         return 4;
        case MainButtonId::Rejoin:       return 5;
        case MainButtonId::Count:        break;
    }
    return -1;
}

struct MainButtonLayout {
    MainButtonId id{MainButtonId::SinglePlayer};
    LayoutRect rect{};
    std::string label;
    std::string subtitle;
    bool primary{false};
    bool accent_gold{false};
    bool destructive{false};
};

struct SubControlLayout {
    MenuId id{MenuId::None};
    MenuKind kind{MenuKind::Button};
    LayoutRect rect{};
    std::string text;
    std::string value;
    MenuTone tone{MenuTone::Normal};
    bool selected{false};
    bool pressed{false};
    bool caret{false};
    bool all_selected{false};
    uint8_t team{0};
    bool primary{false};
};

class StartMenu3D {
public:
    StartMenu3D() = default;

    void set_data_root(std::string root) { data_root_ = std::move(root); }
    void set_version_text(std::string version) { version_text_ = std::move(version); }

    /// Called when entering AppState::StartMenu: starts smooth entrance animation and resets press capture.
    void enter(const StartMenu& menu, bool animate = true) noexcept;

    /// Triggers a panel transition animation (e.g. returning from Map Selection or switching sub-panels).
    void trigger_transition(float direction = -1.0f) noexcept { transition_.trigger(direction); }
    void snap_transition() noexcept { transition_.snap_complete(); }
    const ScreenTransition& transition() const noexcept { return transition_; }
    const LogoDirtParticles& logo_particles() const noexcept { return logo_particles_; }

    /// Advances smooth hover/press glow animations and panel cross-fade/slide transitions.
    void update(float dt_seconds, const StartMenu& menu) noexcept;

    /// Computes responsive main-panel layout (logo rect + left-third dark-glass button stack + version pill).
    void compute_main_layout(int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                             LayoutRect& out_logo,
                             std::vector<MainButtonLayout>& out_buttons,
                             LayoutRect& out_notice,
                             LayoutRect& out_version_pill) const;

    /// Computes frosted dark-glass card and control rectangles for StartMenu sub-panels (Host/Join/Single/Connecting/Room).
    void compute_subpanel_layout(int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                                 LayoutRect& out_card,
                                 std::string& out_title,
                                 std::vector<SubControlLayout>& out_controls,
                                 std::string& out_hint,
                                 std::string& out_server) const;

    /// Input handlers (pointer coordinates in picture space, matching Application::picture_).
    void on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h, StartMenu& menu);
    bool on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h, StartMenu& menu);
    StartMenuAction on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h, StartMenu& menu);
    StartMenuAction on_key(SDL_Keycode key, uint16_t modifiers, bool repeat, StartMenu& menu);
    void on_text(const std::string& text, StartMenu& menu);

    /// Renders the 3D Start Menu (left dark scrim, reimagined 3D ants! logo, dark-glass buttons or sub-panel).
    /// When `has_live_backdrop` is true, assumes MenuBackdrop3D has already rendered the live 3D scene behind it.
    void render(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                bool has_live_backdrop = false) const;

    MainButtonId selected_main() const noexcept { return selected_main_; }
    MainButtonId hovered_main() const noexcept { return hovered_main_; }
    MainButtonId pressed_main() const noexcept { return pressed_main_; }
    float hover_glow(MainButtonId id) const noexcept {
        const size_t idx = static_cast<size_t>(id);
        return idx < hover_glow_.size() ? hover_glow_[idx] : 0.0f;
    }
    /// Smooth ease-out horizontal hover nudge (+0..+5 px) for secondary Start Menu buttons.
    int32_t hover_nudge_px(MainButtonId id) const noexcept {
        if (id == MainButtonId::SinglePlayer || id == MainButtonId::Count) return 0;
        return static_cast<int32_t>(std::lround(5.0f * ease_out_cubic(hover_glow(id))));
    }
    /// Tactile physical press sink (+2 px downward shift while pressed).
    int32_t press_sink_px(MainButtonId id) const noexcept {
        return (pressed_main_ == id && id != MainButtonId::Count) ? 2 : 0;
    }

    /// Resolves `assets/ui_3d/<name>` with optional `data_root_`.
    std::string asset_path(const char* rel) const;

private:
    static constexpr size_t kMainCount = static_cast<size_t>(MainButtonId::Count);

    StartMenuAction activate_main_button(MainButtonId id, StartMenu& menu);
    void open_start_menu_panel(StartMenu& menu, MenuId trigger_id);
    bool forward_subpanel_mouse(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h,
                                StartMenu& menu, uint8_t event_kind, uint8_t button);
    std::vector<MainButtonId> visible_main_ids(const StartMenu& menu) const;
    void ensure_valid_main_selection(const StartMenu& menu) noexcept;
    void emit_button_burst(MainButtonId id, const std::vector<MainButtonLayout>& buttons, bool press_kick) noexcept;
    void emit_button_burst_for_id(MainButtonId id, const StartMenu& menu, bool press_kick);

    std::string data_root_;
    std::string version_text_;
    ScreenTransition transition_{};
    LogoDirtParticles logo_particles_{};
    MenuPanel last_panel_{MenuPanel::Main};
    MainButtonId selected_main_{MainButtonId::SinglePlayer};
    MainButtonId hovered_main_{MainButtonId::Count};
    MainButtonId pressed_main_{MainButtonId::Count};
    MenuId sub_pressed_{MenuId::None};
    std::array<float, kMainCount> hover_glow_{};
    float pulse_sec_{0.0f};
    double main_since_ms_{0.0};
    double clock_ms_{0.0};
    mutable int32_t last_canvas_w_{960};
    mutable int32_t last_canvas_h_{540};
};

}  // namespace ants::app::ui_3d
