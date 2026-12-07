#pragma once

// Full-screen dark-glass "ONLINE LOBBIES" cross-play browser (Desktop & Web), matching Preview 3.
// Left column (~64%): "+ Quick Host", optional "Room title (optional)..." input, [Public | Private] toggle,
// inline "Join with Code" input + [Join], and expanded scrollable Active Room Cards (Open Public emerald,
// Locked Private slate with "Code required" and NO code/title/Join button, Live Match amber).
// Right column (~34%): embedded HubChatPanel3D ("ANTS & UNCLES LOBBY") + Discord sign-in modal.
// Compiles independently of lobby_directory.hpp and hub_client.hpp using plain data views.

#include <array>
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

#include "ants_app/hub_chat_panel_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/ui_transition.hpp"

namespace ants::app::ui_3d {

enum class LobbyCardKind : uint8_t {
    OpenPublic = 0,
    LockedPrivate = 1,
    LiveMatch = 2
};

struct LobbyCardView {
    LobbyCardKind kind{LobbyCardKind::OpenPublic};
    uint32_t slot_number{1};
    std::string room_code;        // populated for OpenPublic; never displayed or exposed for LockedPrivate
    std::string room_title;       // optional custom public room title; never populated for LockedPrivate
    std::string map_file;         // e.g. "TREASURE.LVL" (for 3D preview thumbnail)
    std::string map_title;        // e.g. "TREASURE"
    std::string host_name;
    HubClientPlatform host_platform{HubClientPlatform::Unknown};
    uint8_t people{1};
    uint8_t capacity{4};
    uint8_t game_mode{0};         // 0 = Highest Score, 1 = 187 Kills
    bool fog_of_war{false};
    uint32_t minutes{12};
    uint32_t elapsed_seconds{0};  // for LiveMatch "LIVE · MM:SS"
    std::string live_summary;     // e.g. "Sam [Web] vs Alex [Desktop] · 2v2"
    std::array<bool, 4> seat_occupied{};
    std::array<uint8_t, 4> seat_colors{{0, 1, 2, 3}};
};

struct LobbyDirectoryView {
    std::vector<LobbyCardView> cards;
    uint32_t next_host_slot{1};
    uint32_t open_count{0};
    uint32_t active_count{0};
    bool loading{false};
    std::string error_text;
};

enum class OnlineLobbiesActionKind : uint8_t {
    None = 0,
    Back,
    Refresh,
    HostNextAvailable,   // slot = next_host_slot, is_private = host_private_, text = optional room_title
    JoinRoom,            // text = room_code (OpenPublic card)
    JoinWithCode,        // text = entered code
    SendHubChat,         // text = hub chat line
    SignInWithDiscord,
    SignOutDiscord,
    ReopenDiscordLogin,
    CancelDiscordLogin
};

struct OnlineLobbiesAction {
    OnlineLobbiesActionKind kind{OnlineLobbiesActionKind::None};
    std::string text;
    uint32_t slot{0};
    bool is_private{false};
};

struct OnlineLobbies3DLayout {
    LayoutRect canvas{};
    LayoutRect header_bar{};
    LayoutRect btn_refresh{};
    LayoutRect btn_back{};
    DiscordPillLayout discord_pill{};

    // Left column (~64%)
    LayoutRect left_col{};
    LayoutRect btn_host_next{};
    LayoutRect title_input{};
    LayoutRect btn_vis_public{};
    LayoutRect btn_vis_private{};
    LayoutRect code_input{};
    LayoutRect btn_code_join{};
    LayoutRect section_header{};
    LayoutRect cards_viewport{};
    LayoutRect cards_scrollbar{};
    int32_t card_h{74};
    int32_t card_gap{8};

    // Right column (~34%)
    LayoutRect hub_panel{};
};

class OnlineLobbies3D {
public:
    OnlineLobbies3D() = default;

    using ThumbResolver = std::function<std::string(const std::string& map_file)>;

    void set_data_root(std::string root) { data_root_ = std::move(root); }
    void set_version_text(std::string version) { version_text_ = std::move(version); }
    /// Installs a cached/async HD thumbnail resolver (backed by MapCatalogClient + MapThumbFetcher) for room cards.
    void set_thumb_resolver(ThumbResolver resolver) { thumb_resolver_ = std::move(resolver); }

    void enter(bool animate = true) noexcept;
    void trigger_transition(float direction = 1.0f) noexcept { transition_.trigger(direction); }
    void snap_transition() noexcept { transition_.snap_complete(); }
    const ScreenTransition& transition() const noexcept { return transition_; }

    /// Directory & host visibility state.
    void set_directory(LobbyDirectoryView view);
    const LobbyDirectoryView& directory() const noexcept { return directory_; }

    void set_host_private(bool is_private) noexcept { host_private_ = is_private; }
    bool is_host_private() const noexcept { return host_private_; }

    void set_status_notice(std::string notice) { status_notice_ = std::move(notice); }
    const std::string& status_notice() const noexcept { return status_notice_; }

    const std::string& title_input_text() const noexcept { return title_input_; }
    void set_title_input_text(std::string title);
    bool is_title_focused() const noexcept { return title_focused_; }
    const std::string& code_input_text() const noexcept { return code_input_; }
    void set_code_input_text(std::string code) { code_input_ = std::move(code); }
    bool is_code_focused() const noexcept { return code_focused_; }
    bool is_text_focused() const noexcept { return code_focused_ || title_focused_ || hub_chat_.is_input_focused(); }

    /// Hub chat & Discord account state (delegated to embedded HubChatPanel3D).
    HubChatPanel3D& hub_chat() noexcept { return hub_chat_; }
    const HubChatPanel3D& hub_chat() const noexcept { return hub_chat_; }
    void set_hub_account(const HubAccountView& account) { hub_chat_.set_account(account); }
    void set_hub_messages(std::vector<HubChatLineView> messages) { hub_chat_.set_messages(std::move(messages), false); }
    void append_hub_message(HubChatLineView message) { hub_chat_.append_message(std::move(message), false); }
    void set_hub_online_players(std::vector<HubOnlinePlayerView> players) { hub_chat_.set_online_players(std::move(players)); }
    void set_hub_online_count(uint32_t count) noexcept { hub_chat_.set_online_count(count); }
    void set_hub_login_modal(const HubLoginModalState& modal) { hub_chat_.set_login_modal(modal); }
    void note_hub_error(std::string_view code, uint32_t retry_after_ms = 0) { hub_chat_.note_server_error(code, retry_after_ms); }

    void update(float dt_seconds) noexcept;

    OnlineLobbies3DLayout compute_layout(int32_t canvas_w, int32_t canvas_h, const IRenderer* metrics = nullptr) const noexcept;

    void on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h);
    bool on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h);
    OnlineLobbiesAction on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h);
    void on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h);
    OnlineLobbiesAction on_key(SDL_Keycode key, uint16_t modifiers, bool repeat);
    void on_text(const std::string& text);

    void render(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h, bool has_live_backdrop = false) const;

private:
    enum class HitKind : uint8_t {
        None = 0,
        Refresh,
        Back,
        HostNext,
        TitleInput,
        VisPublic,
        VisPrivate,
        CodeInput,
        CodeJoin,
        CardJoin
    };

    struct HitTarget {
        HitKind kind{HitKind::None};
        int32_t index{-1};
        bool operator==(const HitTarget& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    static OnlineLobbiesAction translate_hub_action(const HubPanelAction& act);
    LayoutRect card_join_rect(const LayoutRect& card_rect) const noexcept;
    HitTarget hit_test(int32_t x, int32_t y, const OnlineLobbies3DLayout& lay) const noexcept;
    void clamp_scroll(const OnlineLobbies3DLayout& lay) noexcept;
    std::string thumbnail_asset_path(const std::string& map_file) const;

    std::string data_root_;
    std::string version_text_;
    ThumbResolver thumb_resolver_;
    LobbyDirectoryView directory_{};
    bool host_private_{false};
    std::string title_input_;
    bool title_focused_{false};
    std::string code_input_;
    bool code_focused_{false};
    std::string status_notice_;

    int32_t cards_scroll_px_{0};
    HitTarget hovered_{};
    HitTarget pressed_{};

    HubChatPanel3D hub_chat_{};
    ScreenTransition transition_{};
    double clock_ms_{0.0};
};

}  // namespace ants::app::ui_3d
