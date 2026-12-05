#pragma once

// Modern floating League-of-Legends-style 3D HUD (active exclusively in 3D view unless ANTS_CLASSIC_HUD=1).
// Full-bleed 100% 3D viewport with sleek dark-glass floating panels:
//   - Top-Left: Compact scoreboard pill (map name, live timer, 4 team score pills, local highlight, ALLY badge)
//   - Top-Right: Compact system bar (Allies, Help, Options, Quit) + Allies popover hooked into HUD alliance modals
//   - Bottom-Left: Auto-hiding translucent chat/news feed + [All]/[Team] pills + Enter input (fades to compact chip after 8s idle)
//   - Bottom-Center: Minimal selection card (hidden when unselected; Hatch button beside card on own anthill;
//                    NO Move / Stop / Plant Bomb / Attack action buttons)
//   - Bottom-Right: Framed modern RTS tactical minimap (NO +/- zoom buttons)

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

namespace hud_3d {

/// Returns true when the optional ANTS_CLASSIC_HUD=1 environment escape hatch forces the 1998 HUD in 3D view.
bool classic_hud_env_override() noexcept;

/// Formats a map path or name (e.g. "Maps/TREASURE.LVL") into a clean compact display label ("TREASURE").
std::string format_map_name(const std::string& path_or_name);

/// Lightweight snapshot of a HUD chat/news entry for translucent 3D feed rendering.
struct ChatItem {
    std::string header;
    std::string body;
    uint8_t color{5};
    uint32_t posted_ms{0};
};

/// Computed pixel rectangles for every floating panel and interactive control in the modern 3D HUD.
struct Layout {
    LayoutRect canvas{};
    LayoutRect scoreboard{};
    std::array<LayoutRect, 4> team_pills{};

    LayoutRect system_bar{};
    LayoutRect btn_allies{};
    LayoutRect btn_help{};
    LayoutRect btn_options{};
    LayoutRect btn_quit{};

    LayoutRect allies_popover{};
    std::array<LayoutRect, 4> ally_row_buttons{};

    LayoutRect chat_panel{};
    LayoutRect chat_feed{};
    LayoutRect btn_chat_all{};
    LayoutRect btn_chat_team{};
    LayoutRect chat_input{};
    LayoutRect chat_chip{};

    LayoutRect selection_card{};
    LayoutRect btn_hatch{};

    LayoutRect minimap_frame{};
    LayoutRect minimap_header{};
    LayoutRect minimap_well{};
    LayoutRect minimap_radar{};

    static LayoutRect fit_radar_rect(const LayoutRect& well, int32_t map_w, int32_t map_h) noexcept;

    static Layout compute(const ScreenLayout& screen,
                          int32_t map_w,
                          int32_t map_h,
                          bool chat_writable,
                          bool selection_visible,
                          bool hatch_visible,
                          bool allies_open,
                          const std::array<uint8_t, 4>& ally_row_teams,
                          int32_t ally_row_count,
                          uint8_t local_team,
                          uint8_t local_ally) noexcept;

    /// Returns true if (x, y) lands inside any currently visible floating HUD panel (shields battlefield input).
    bool shields_point(int32_t x,
                       int32_t y,
                       bool chat_visible,
                       bool selection_visible,
                       bool hatch_visible,
                       bool allies_open,
                       bool chat_auto_hidden = false) const noexcept;
};

/// Action emitted by Hud3D pointer handlers for HUD to execute cleanly through its existing pipelines.
enum class Action : uint8_t {
    None = 0,
    Consumed,
    OpenHelp,
    OpenOptions,
    OpenQuit,
    SendChatAll,
    SendChatTeam,
    Hatch,
    TeamUp,
    BreakAlly,
    StartRadarDrag,
    RightClickRadar,
    StartChatDrag,
};

/// Read-only frame state handed to Hud3D::render().
struct RenderParams {
    uint8_t local_team{0};
    uint8_t roster_mask{0x0F};
    const std::array<std::string, 4>* team_names{nullptr};
    std::string player_name;
    uint32_t selected_ant_id{0};
    const std::vector<uint32_t>* selected_ant_ids{nullptr};
    int32_t selected_base_team_id{-1};
    bool chat_writable{true};
    bool is_on_team{false};
    std::string chat_input;
    bool chat_caret_visible{false};
    const std::vector<ChatItem>* chat_items{nullptr};
    bool status_visible{false};
    std::string status_text;
    bool show_quick_help{false};
    bool menu_latched{false};
    bool show_quit_dialog{false};
    bool ally_possible{false};
    uint32_t now_ms{0};
};

/// Stateful controller & renderer for the modern floating 3D HUD.
class Hud3D {
public:
    static constexpr uint32_t kChatHideDelayMs = 8000u;
    static constexpr uint32_t kChatFadeDurationMs = 600u;

    Hud3D() = default;

    void reset_match_state() noexcept;
    void set_map_name(std::string name);
    const std::string& map_name() const noexcept { return map_name_; }
    /// Smooth opening fly-in entrance progress in [0, 1] (1 = fully settled in corners).
    void set_entrance_progress(float progress) noexcept { entrance_progress_ = std::clamp(progress, 0.0f, 1.0f); }
    float entrance_progress() const noexcept { return entrance_progress_; }

    /// Marks chat as actively used at now_ms (wakes auto-hidden chat immediately).
    void note_chat_activity(uint32_t now_ms) noexcept;

    /// Tracks inactivity for auto-hiding the 3D chat box (8.0s steady, 600ms fade -> compact corner chip).
    void sync_chat_activity(uint32_t now_ms,
                            size_t item_count,
                            uint32_t newest_posted_ms,
                            bool has_input) noexcept;

    float chat_alpha() const noexcept { return chat_alpha_; }
    bool chat_auto_hidden() const noexcept { return chat_visible_ && chat_alpha_ <= 0.001f; }
    bool chat_panel_active() const noexcept { return chat_visible_ && chat_alpha_ > 0.001f; }
    LayoutRect chat_interactive_rect() const noexcept {
        if (!chat_visible_) return LayoutRect{};
        return chat_auto_hidden() ? layout_.chat_chip : layout_.chat_panel;
    }

    /// Recomputes layout geometry from layout + selection flags without requiring a live WorldState.
    void sync_layout_only(const ScreenLayout& screen,
                          int32_t map_w,
                          int32_t map_h,
                          uint8_t local_team,
                          bool chat_writable,
                          bool has_chat_entries,
                          bool has_selected_ants,
                          int32_t selected_base_team_id) noexcept;

    /// Recomputes exact layout & panel visibility against the live simulation world.
    void sync_world(const ScreenLayout& screen,
                    const sim::WorldState& world,
                    uint8_t local_team,
                    uint8_t roster_mask,
                    uint32_t selected_ant_id,
                    const std::vector<uint32_t>& selected_ant_ids,
                    int32_t selected_base_team_id,
                    bool chat_writable,
                    bool has_chat_entries,
                    int32_t map_w,
                    int32_t map_h) noexcept;

    const Layout& layout() const noexcept { return layout_; }
    LayoutRect minimap_rect_for_map(const ScreenLayout& screen, int32_t map_w, int32_t map_h) const noexcept;

    bool selection_visible() const noexcept { return selection_visible_; }
    bool hatch_visible() const noexcept { return hatch_visible_; }
    bool chat_visible() const noexcept { return chat_visible_; }
    bool allies_open() const noexcept { return allies_open_; }
    void close_allies() noexcept { allies_open_ = false; }

    /// Active Enter-key channel target: respects [All]/[Team] toggle while allied.
    bool chat_target_team(bool is_on_team) const noexcept {
        if (!is_on_team) return false;
        return chat_target_explicit_ ? chat_target_team_ : true;
    }

    bool shields_point(int32_t x, int32_t y) const noexcept {
        return layout_.shields_point(x, y, chat_visible_, selection_visible_, hatch_visible_,
                                     allies_open_, chat_auto_hidden());
    }

    bool is_any_button_pressed() const noexcept;
    void cancel_press() noexcept;

    Action handle_mouse_down(int32_t x,
                             int32_t y,
                             uint8_t button,
                             bool chat_writable,
                             bool is_on_team,
                             uint32_t eggs_now,
                             bool ally_possible,
                             uint8_t current_ally,
                             uint32_t now_ms,
                             uint8_t& out_target_team) noexcept;

    Action handle_mouse_up(int32_t x,
                           int32_t y,
                           uint8_t button,
                           bool chat_writable,
                           bool is_on_team,
                           uint32_t eggs_now,
                           bool ally_possible,
                           uint8_t current_ally,
                           uint8_t& out_target_team) noexcept;

    bool handle_mouse_motion(int32_t x, int32_t y) noexcept;

    void render(IRenderer& renderer,
                const sim::WorldState& world,
                const RenderParams& params,
                const std::function<void(const LayoutRect&)>& draw_radar_fn);

private:
    enum class Control : uint8_t {
        None = 0,
        Allies,
        Help,
        Options,
        Quit,
        ChatAll,
        ChatTeam,
        Hatch,
        AllyRow0,
        AllyRow1,
        AllyRow2,
        AllyRow3,
    };

    Control hit_control(int32_t x, int32_t y, bool chat_writable, bool is_on_team) const noexcept;
    LayoutRect control_rect(Control ctrl) const noexcept;

    Layout layout_{};
    std::string map_name_{"ANTS"};
    bool selection_visible_{false};
    bool hatch_visible_{false};
    bool chat_visible_{true};
    bool allies_open_{false};
    bool chat_target_team_{false};
    bool chat_target_explicit_{false};
    bool chat_hovered_{false};
    bool chip_hovered_{false};
    bool chat_activity_initialized_{false};
    bool chat_wake_pending_{false};
    Control hovered_{Control::None};
    Control pressed_{Control::None};
    std::array<uint8_t, 4> ally_row_teams_{255, 255, 255, 255};
    int32_t ally_row_count_{0};
    uint8_t local_team_{0};
    uint8_t local_ally_{255};
    uint32_t hatch_flash_until_ms_{0};
    uint32_t chat_last_activity_ms_{0};
    uint32_t chat_last_newest_ms_{0};
    uint32_t last_now_ms_{0};
    size_t chat_last_item_count_{0};
    float chat_alpha_{1.0f};
    float entrance_progress_{1.0f};
};

}  // namespace hud_3d

}  // namespace ants::app
