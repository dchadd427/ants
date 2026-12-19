#pragma once

// Modern 3D Branded "ants!" Start Menu (active exclusively in 3D view).
// Renders over the live real-time 3D perspective fly-over backdrop (MenuBackdrop3D) + reimagined 3D ants_logo.png
// (strictly "ants!", zero 1998 bitmap reuse, zero publisher trademark, zero subtitle) with a sleek dark-glass
// left-third button stack (Single Player primary emerald, optional Online Lobbies with live open-room badge,
// Host Online, Join with Code, Options, plus optional Rejoin offer), top-right Discord profile pill and Quit,
// right-half docked Ants & Uncles Lobby Hub Chat panel, and Discord sign-in handoff modal.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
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

#include "ants_app/hub_chat_panel_3d.hpp"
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
    StartTutorial,
    OpenOnlineLobbies,
    OpenOptions,
    Quit,
    SendHubChat,
    SignInWithDiscord,
    SignOutDiscord,
    ReopenDiscordLogin,
    CancelDiscordLogin
};

/// Main-panel button identifiers in the 3D Start Menu stack.
enum class MainButtonId : uint8_t {
    Rejoin = 0,
    SinglePlayer,
    InteractiveTutorial,
    OnlineLobbies,
    HostOnline,
    JoinWithCode,
    Options,
    Quit,
    Count
};

/// Maps a Start Menu button id to its 64x64 horizontal slot index in assets/ui_3d/btn_icons.png.
inline constexpr int32_t main_button_icon_slot(MainButtonId id) noexcept {
    switch (id) {
        case MainButtonId::SinglePlayer:        return 0;
        case MainButtonId::InteractiveTutorial: return -1;
        case MainButtonId::OnlineLobbies:       return 1;
        case MainButtonId::HostOnline:    return 1;
        case MainButtonId::JoinWithCode:  return 2;
        case MainButtonId::Options:       return 3;
        case MainButtonId::Quit:          return 4;
        case MainButtonId::Rejoin:        return 5;
        case MainButtonId::Count:         break;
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
    bool accent_emerald{false};
    std::string badge;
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
    bool identity_pill{false};
    LayoutRect seg_left{};
    LayoutRect seg_right{};
};

class StartMenu3D {
public:
    StartMenu3D() = default;

    void set_data_root(std::string root) { data_root_ = std::move(root); }
    void set_version_text(std::string version) { version_text_ = std::move(version); }

    /// Enables the Online Lobbies button, top-right Discord pill, and docked Ants & Uncles Hub panel (Preview 1 v2).
    void set_online_hub_enabled(bool enabled) noexcept { online_hub_enabled_ = enabled; }
    bool online_hub_enabled() const noexcept { return online_hub_enabled_; }

    void set_open_lobby_count(uint32_t count) noexcept {
        open_lobby_count_ = count;
        online_hub_enabled_ = true;
    }
    uint32_t open_lobby_count() const noexcept { return open_lobby_count_; }

    /// Docked Hub Chat & Discord profile/modal accessors (plain data views decoupled from hub_client.hpp).
    HubChatPanel3D& hub_chat() noexcept { return hub_chat_; }
    const HubChatPanel3D& hub_chat() const noexcept { return hub_chat_; }
    void set_hub_account(const HubAccountView& account) {
        online_hub_enabled_ = true;
        hub_chat_.set_account(account);
        set_signed_in_identity(account.signed_in && !account.display_name.empty(), account.display_name);
    }
    /// Syncs signed-in Discord / Hub identity so 3D Host & Join modals hide editable Player Name fields.
    void set_signed_in_identity(bool signed_in, std::string display_name);
    bool is_signed_in_identity() const noexcept { return signed_in_identity_ && !signed_in_name_.empty(); }
    const std::string& signed_in_display_name() const noexcept { return signed_in_name_; }
    void set_hub_messages(std::vector<HubChatLineView> messages) { hub_chat_.set_messages(std::move(messages), false); }
    void append_hub_message(HubChatLineView message) { hub_chat_.append_message(std::move(message), false); }
    void set_hub_online_players(std::vector<HubOnlinePlayerView> players) { hub_chat_.set_online_players(std::move(players)); }
    void set_hub_online_count(uint32_t count) noexcept { hub_chat_.set_online_count(count); }
    void set_hub_login_modal(const HubLoginModalState& modal) {
        if (modal.open) online_hub_enabled_ = true;
        hub_chat_.set_login_modal(modal);
    }
    void note_hub_error(std::string_view code, uint32_t retry_after_ms = 0) {
        hub_chat_.note_server_error(code, retry_after_ms);
    }
    bool is_hub_input_focused() const noexcept { return online_hub_enabled_ && hub_chat_.is_input_focused(); }

    /// Returns and clears the chat message submitted when StartMenuAction::SendHubChat is emitted.
    std::string take_pending_hub_chat() {
        std::string out = std::move(pending_hub_chat_);
        pending_hub_chat_.clear();
        return out;
    }

    /// Called when entering AppState::StartMenu: starts smooth entrance animation and resets press capture.
    void enter(const StartMenu& menu, bool animate = true) noexcept;

    /// Triggers a panel transition animation (e.g. returning from Map Selection or switching sub-panels).
    void trigger_transition(float direction = -1.0f) noexcept { transition_.trigger(direction); }
    void snap_transition() noexcept { transition_.snap_complete(); }
    const ScreenTransition& transition() const noexcept { return transition_; }
    const LogoDirtParticles& logo_particles() const noexcept { return logo_particles_; }

    /// Advances smooth hover/press glow animations and panel cross-fade/slide transitions.
    void update(float dt_seconds, const StartMenu& menu) noexcept;

    /// Computes responsive main-panel layout (logo rect + left-third dark-glass button stack + header Quit + version pill).
    void compute_main_layout(int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                             LayoutRect& out_logo,
                             std::vector<MainButtonLayout>& out_buttons,
                             LayoutRect& out_notice,
                             LayoutRect& out_version_pill) const;

    /// Computes top-right Discord pill and right-half docked Ants & Uncles Hub card bounds.
    void compute_hub_layout(int32_t canvas_w, int32_t canvas_h,
                            DiscordPillLayout& out_pill,
                            LayoutRect& out_panel,
                            const IRenderer* metrics = nullptr) const noexcept;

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
    void on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h, const StartMenu& menu);
    StartMenuAction on_key(SDL_Keycode key, uint16_t modifiers, bool repeat, StartMenu& menu);
    void on_text(const std::string& text, StartMenu& menu);

    /// Renders the 3D Start Menu (left dark scrim, reimagined 3D ants! logo, dark-glass buttons or sub-panel,
    /// plus Discord pill, docked Ants & Uncles Hub chat panel, and Discord login modal when enabled).
    void render(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                bool has_live_backdrop = false) const;

    MainButtonId selected_main() const noexcept { return selected_main_; }
    MainButtonId hovered_main() const noexcept { return hovered_main_; }
    MainButtonId pressed_main() const noexcept { return pressed_main_; }
    MenuId selected_subpanel_control(const StartMenu& menu) const noexcept { return effective_sub_selected(menu); }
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
    enum class VisibilitySeg : uint8_t { None = 0, Public, Private };

    StartMenuAction translate_hub_action(const HubPanelAction& act);
    StartMenuAction activate_main_button(MainButtonId id, StartMenu& menu);
    void open_start_menu_panel(StartMenu& menu, MenuId trigger_id);
    std::vector<MenuId> visible_subpanel_ids(const StartMenu& menu) const;
    MenuId effective_sub_selected(const StartMenu& menu) const noexcept;
    void sync_menu_focus_to(StartMenu& menu, MenuId target, bool select_all_if_field);
    void submit_subpanel_with_identity(StartMenu& menu, MenuId target);
    void handle_subpanel_key(SDL_Keycode key, uint16_t modifiers, bool repeat, StartMenu& menu);
    bool forward_subpanel_mouse(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h,
                                StartMenu& menu, uint8_t event_kind, uint8_t button);
    std::vector<MainButtonId> visible_main_ids(const StartMenu& menu) const;
    void ensure_valid_main_selection(const StartMenu& menu) noexcept;
    void emit_button_burst(MainButtonId id, const std::vector<MainButtonLayout>& buttons, bool press_kick) noexcept;
    void emit_button_burst_for_id(MainButtonId id, const StartMenu& menu, bool press_kick);

    std::string data_root_;
    std::string version_text_;
    bool online_hub_enabled_{false};
    uint32_t open_lobby_count_{0};
    bool signed_in_identity_{false};
    std::string signed_in_name_;
    HubChatPanel3D hub_chat_{};
    std::string pending_hub_chat_;

    ScreenTransition transition_{};
    LogoDirtParticles logo_particles_{};
    MenuPanel last_panel_{MenuPanel::Main};
    MainButtonId selected_main_{MainButtonId::SinglePlayer};
    MainButtonId hovered_main_{MainButtonId::Count};
    MainButtonId pressed_main_{MainButtonId::Count};
    MenuId sub_selected_{MenuId::None};
    MenuId sub_pressed_{MenuId::None};
    VisibilitySeg vis_hovered_{VisibilitySeg::None};
    VisibilitySeg vis_pressed_{VisibilitySeg::None};
    std::array<float, kMainCount> hover_glow_{};
    float pulse_sec_{0.0f};
    double main_since_ms_{0.0};
    double clock_ms_{0.0};
    mutable int32_t last_canvas_w_{960};
    mutable int32_t last_canvas_h_{540};
};

}  // namespace ants::app::ui_3d
