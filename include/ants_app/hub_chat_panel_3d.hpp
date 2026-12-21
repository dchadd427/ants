#pragma once

// Reusable dark-glass "ANTS & UNCLES LOBBY" Hub Chat panel, top-right Discord Profile Pill,
// and Discord System-Browser Sign-In Handoff Modal for 3D UI screens (StartMenu3D, OnlineLobbies3D,
// and MapSelect3D's Hub tab). Uses pure plain data structs so it compiles independently of hub_client.hpp.

#include <cstdint>
#include <functional>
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

#include "ants_app/chat_rate_limiter.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"

namespace ants::app::ui_3d {

enum class HubClientPlatform : uint8_t {
    Unknown = 0,
    Web = 1,
    Desktop = 2
};

struct HubAccountView {
    bool signed_in{false};
    bool verified{false};
    bool is_mod{false};
    std::string display_name;
    std::string handle;
    std::string auth_origin{"https://play.playants.org"};
    bool hub_connected{false};
    std::string connection_status;
    uint32_t retry_in_ms{0};
    uint32_t reconnect_attempt{0};
    std::function<void()> on_retry_reconnect;
};

struct HubChatLineView {
    std::string id;
    std::string timestamp;  // e.g. "12:48"
    std::string sender;
    std::string text;
    HubClientPlatform platform{HubClientPlatform::Unknown};
    bool is_mod{false};
    bool is_verified{false};
    bool is_system{false};
};

struct HubOnlinePlayerView {
    std::string name;
    HubClientPlatform platform{HubClientPlatform::Unknown};
    bool is_mod{false};
    bool is_verified{false};
    std::string activity;  // e.g. "In Lobby #1", "In Match", "Browsing"
};

enum class HubLoginStage : uint8_t {
    Idle = 0,
    Starting = 1,
    WaitingForBrowser = 2,
    Finalizing = 3,
    Error = 4
};

struct HubLoginModalState {
    bool open{false};
    HubLoginStage stage{HubLoginStage::Idle};
    std::string auth_origin{"https://play.playants.org"};
    std::string status_text;
};

enum class HubChatTab : uint8_t {
    Chat = 0,
    OnlinePlayers = 1
};

enum class HubChatPanelStyle : uint8_t {
    DockedCard = 0,      // Full card with header, online pill, tabs, feed, composer/guest-lock, caption
    EmbeddedInRoom = 1   // Embedded inside MapSelect3D bottom-center card (parent draws tab strip)
};

enum class HubPanelActionKind : uint8_t {
    None = 0,
    SendHubChat,
    SignInWithDiscord,
    SignOut,
    ReopenLoginBrowser,
    CancelLogin
};

struct HubPanelAction {
    HubPanelActionKind kind{HubPanelActionKind::None};
    std::string text;
};

struct DiscordPillLayout {
    LayoutRect pill{};
    LayoutRect sign_out{};
    bool compact{false};
};

struct HubChatPanelLayout {
    LayoutRect card{};
    LayoutRect header{};
    LayoutRect tab_chat{};
    LayoutRect tab_online{};
    LayoutRect offline_bar{};
    LayoutRect retry_btn{};
    LayoutRect feed{};
    LayoutRect scrollbar{};
    LayoutRect toast{};
    LayoutRect composer_input{};
    LayoutRect composer_send{};
    LayoutRect guest_box{};
    LayoutRect guest_signin_btn{};
    LayoutRect footer_caption{};
};

struct HubLoginModalLayout {
    LayoutRect card{};
    LayoutRect btn_reopen{};
    LayoutRect btn_cancel{};
};

class HubChatPanel3D {
public:
    HubChatPanel3D() = default;

    /// Data setters (plain structs decoupled from HubWsClient).
    void set_account(const HubAccountView& account);
    const HubAccountView& account() const noexcept { return account_; }

    void set_messages(std::vector<HubChatLineView> messages, bool hidden = false, uint32_t live_count = 0u);
    void append_message(HubChatLineView message, bool count_unread = false);
    const std::vector<HubChatLineView>& messages() const noexcept { return messages_; }

    void set_online_players(std::vector<HubOnlinePlayerView> players);
    void set_online_count(uint32_t count) noexcept { online_count_override_ = count; has_online_override_ = true; }
    uint32_t effective_online_count() const noexcept;
    const std::vector<HubOnlinePlayerView>& online_players() const noexcept { return online_players_; }

    void set_login_modal(const HubLoginModalState& modal) { login_modal_ = modal; }
    const HubLoginModalState& login_modal() const noexcept { return login_modal_; }
    bool is_login_modal_open() const noexcept { return login_modal_.open; }

    /// Passes a hub server error code (`rate`, `quota`, `muted`, `banned`, `young`, `long`, `login`)
    /// so the amber cooldown / moderation banner appears immediately above the composer.
    void note_server_error(std::string_view code, uint32_t retry_after_ms = 0);
    void clear_rate_notice() noexcept { rate_limiter_.clear_notice(); }
    std::string active_rate_notice() const;

    HubChatTab active_tab() const noexcept { return active_tab_; }
    void set_active_tab(HubChatTab tab) noexcept;

    uint32_t unread_count() const noexcept { return unread_count_; }
    void clear_unread() noexcept { unread_count_ = 0; chat_scroll_from_bottom_px_ = 0; }

    bool is_input_focused() const noexcept { return input_focused_; }
    void set_input_focused(bool focused) noexcept { input_focused_ = focused && account_.signed_in; }
    const std::string& input_text() const noexcept { return input_text_; }
    void clear_input() noexcept { input_text_.clear(); }

    void update(float dt_seconds) noexcept;

    /// Layout helpers.
    static HubChatPanelLayout compute_layout(const LayoutRect& bounds, HubChatPanelStyle style,
                                             bool signed_in, bool has_toast,
                                             bool show_offline_bar = false,
                                             HubChatTab tab = HubChatTab::Chat) noexcept;
    DiscordPillLayout compute_discord_pill(int32_t right_x, int32_t top_y, int32_t height,
                                           bool compact, const IRenderer* metrics = nullptr) const noexcept;
    static HubLoginModalLayout compute_login_modal_layout(int32_t canvas_w, int32_t canvas_h) noexcept;

    /// Card input handlers (coordinates in canvas pixels).
    void on_mouse_move(int32_t x, int32_t y, const LayoutRect& bounds, HubChatPanelStyle style);
    bool on_mouse_down(int32_t x, int32_t y, uint8_t button, const LayoutRect& bounds, HubChatPanelStyle style);
    HubPanelAction on_mouse_up(int32_t x, int32_t y, uint8_t button, const LayoutRect& bounds, HubChatPanelStyle style);
    bool on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, const LayoutRect& bounds, HubChatPanelStyle style);
    HubPanelAction on_key(SDL_Keycode key, uint16_t modifiers, bool repeat);
    bool on_text(const std::string& text);

    /// Top-right Discord pill input handlers.
    void on_pill_mouse_move(int32_t x, int32_t y, const DiscordPillLayout& pill) noexcept;
    bool on_pill_mouse_down(int32_t x, int32_t y, uint8_t button, const DiscordPillLayout& pill) noexcept;
    HubPanelAction on_pill_mouse_up(int32_t x, int32_t y, uint8_t button, const DiscordPillLayout& pill) noexcept;

    /// Discord Sign-In Handoff modal input handlers (call first when is_login_modal_open()).
    void on_modal_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) noexcept;
    bool on_modal_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) noexcept;
    HubPanelAction on_modal_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) noexcept;
    HubPanelAction on_modal_key(SDL_Keycode key, bool repeat) noexcept;

    /// Rendering methods.
    void render_panel(IRenderer& renderer, const LayoutRect& bounds, HubChatPanelStyle style) const;
    void render_discord_pill(IRenderer& renderer, const DiscordPillLayout& pill) const;
    void render_login_modal(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h) const;

    /// Shared crisp vector icon helpers usable by OnlineLobbies3D and MapSelect3D.
    static void draw_discord_badge(IRenderer& renderer, int32_t x, int32_t y, int32_t size, bool on_blurple = false);
    static void draw_lock_icon(IRenderer& renderer, int32_t x, int32_t y, assets::ColorRGBA color);
    static void draw_checkmark_icon(IRenderer& renderer, int32_t x, int32_t y, assets::ColorRGBA color);
    static void draw_online_dot(IRenderer& renderer, int32_t cx, int32_t cy, assets::ColorRGBA color);
    static void draw_clock_icon(IRenderer& renderer, int32_t cx, int32_t cy, assets::ColorRGBA color);
    static void draw_rate_toast(IRenderer& renderer, const LayoutRect& rect, const std::string& notice);

private:
    enum class HitKind : uint8_t {
        None = 0,
        TabChat,
        TabOnline,
        RetryReconnect,
        Input,
        Send,
        GuestSignIn,
        PillMain,
        PillSignOut,
        ModalReopen,
        ModalCancel
    };

    HubPanelAction submit_current_input();
    uint64_t now_ms() const noexcept { return static_cast<uint64_t>(clock_ms_); }
    HitKind hit_test_panel(int32_t x, int32_t y, const HubChatPanelLayout& lay) const noexcept;
    HitKind hit_test_pill(int32_t x, int32_t y, const DiscordPillLayout& pill) const noexcept;

    HubAccountView account_{};
    std::vector<HubChatLineView> messages_;
    std::vector<HubOnlinePlayerView> online_players_;
    uint32_t online_count_override_{0};
    bool has_online_override_{false};
    HubLoginModalState login_modal_{};

    HubChatTab active_tab_{HubChatTab::Chat};
    uint32_t unread_count_{0};
    std::string input_text_;
    bool input_focused_{false};

    int32_t chat_scroll_from_bottom_px_{0};
    int32_t online_scroll_px_{0};
    mutable int32_t last_chat_max_scroll_{0};
    mutable int32_t last_online_max_scroll_{0};

    HitKind hovered_panel_{HitKind::None};
    HitKind pressed_panel_{HitKind::None};
    HitKind hovered_pill_{HitKind::None};
    HitKind pressed_pill_{HitKind::None};
    HitKind hovered_modal_{HitKind::None};
    HitKind pressed_modal_{HitKind::None};

    ChatRateLimiter rate_limiter_{ChatRateProfile::Hub};
    double clock_ms_{0.0};
    double retry_set_clock_ms_{0.0};
    float pulse_sec_{0.0f};
};

}  // namespace ants::app::ui_3d
