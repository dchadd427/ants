#pragma once

// Modern floating League-of-Legends-style 3D HUD (active exclusively in 3D view unless ANTS_CLASSIC_HUD=1).
// Full-bleed 100% 3D viewport with ultra-clean dark-glass widgets:
//   - Top-Right: Ultra-compact single widget (4 team color-dot scores with local gold highlight, live match timer,
//                and one procedural Gear icon button opening the Escape / Game Menu). Top-left & top-center stay
//                100% open & unobstructed (NO map name, NO Allies, NO Help, NO Quit buttons on the playfield).
//   - Bottom-Left: Auto-hiding translucent chat/news feed with LoL-style Enter / Shift+Enter toggleable input bar
//                  (Enter opens Team/default chat or closes empty input; Shift+Enter opens/sends All chat;
//                   fades to compact "Chat [Enter]" corner chip after 8s idle).
//   - Bottom-Center: Own-Anthill Hatch card ONLY (hidden when unselected or when ants are selected;
//                    ZERO ant-selection tray and NO Move / Stop / Plant Bomb / Attack action buttons).
//   - Bottom-Right: Framed modern RTS tactical minimap (NO +/- zoom buttons).

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ants_app/hud_replay_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/team_colors.hpp"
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

/// Computed pixel rectangles for every floating widget and interactive control in the modern 3D HUD.
struct Layout {
    LayoutRect canvas{};

    /// One top-bar score pill: either a single solo seat or 2-3 mutually allied active seats combined into one score.
    struct ScoreGroup {
        uint8_t team_a{0};
        uint8_t team_b{255};
        bool is_allied{false};
        bool active{false};
        uint8_t team_c{255};
        bool has_third() const noexcept { return team_c < 4u; }
    };

    // Unified League-of-Legends-style top-right widget: grouped/solo team scores + live timer + procedural Gear icon button.
    LayoutRect top_bar{};
    uint8_t score_group_count{4};
    std::array<ScoreGroup, 4> score_groups{{
        ScoreGroup{0, 255, false, true},
        ScoreGroup{1, 255, false, true},
        ScoreGroup{2, 255, false, true},
        ScoreGroup{3, 255, false, true},
    }};
    std::array<LayoutRect, 4> score_pills{};
    std::array<LayoutRect, 4> team_pills{};
    LayoutRect timer_rect{};
    LayoutRect btn_options{};

    // Ultra-compact top-right carrying-food indicator (6 px below top_bar, flush right; purely informational).
    LayoutRect carry_badge_single{};
    LayoutRect carry_icon_single{};
    LayoutRect carry_badge_group{};
    LayoutRect carry_icon_group{};

    // Ultra-compact top-right selected specialized power-up class badge (Issue #214; purely informational).
    LayoutRect powerup_badge_single{};
    LayoutRect powerup_icon_single{};
    LayoutRect powerup_badge_group{};
    LayoutRect powerup_icon_group{};

    LayoutRect chat_panel{};
    LayoutRect chat_feed{};
    LayoutRect btn_chat_all{};
    LayoutRect btn_chat_team{};
    LayoutRect chat_input{};
    LayoutRect chat_chip{};

    LayoutRect selection_card{};
    LayoutRect btn_hatch{};
    LayoutRect btn_rally{};
    LayoutRect btn_queue{};
    LayoutRect replay_dock{};

    LayoutRect minimap_frame{};
    LayoutRect minimap_header{};
    LayoutRect minimap_well{};
    LayoutRect minimap_radar{};

    static LayoutRect fit_radar_rect(const LayoutRect& well, int32_t map_w, int32_t map_h) noexcept;

    /// Recomputes top_bar, score_groups, score_pills, team_pills, timer_rect, and btn_options from current alliances/roster.
    void compute_top_bar(const std::array<uint8_t, 4>* alliances = nullptr,
                         uint8_t roster_mask = 0x0Fu,
                         uint8_t dropped_mask = 0u,
                         const std::array<uint8_t, 4>* alliance_masks = nullptr) noexcept;

    /// Bounding rectangle spanning the top-bar score pills strip (x from first pill to last pill right, full top_bar height).
    LayoutRect scores_strip_rect() const noexcept;

    static Layout compute(const ScreenLayout& screen,
                          int32_t map_w,
                          int32_t map_h,
                          bool chat_writable,
                          bool chat_input_open,
                          bool selection_visible,
                          bool hatch_visible,
                          bool replay_dock_visible = false,
                          const std::array<uint8_t, 4>* alliances = nullptr,
                          uint8_t roster_mask = 0x0Fu,
                          uint8_t dropped_mask = 0u,
                          const std::array<uint8_t, 4>* alliance_masks = nullptr,
                          bool replay_dock_has_fog = false,
                          bool touch_ui = false) noexcept;

    /// Returns true if (x, y) lands inside any currently visible floating HUD panel (shields battlefield input).
    bool shields_point(int32_t x,
                       int32_t y,
                       bool chat_visible,
                       bool selection_visible,
                       bool hatch_visible,
                       bool chat_auto_hidden = false,
                       bool replay_dock_visible = false,
                       bool chat_chip_enabled = true) const noexcept;
};

/// Action emitted by Hud3D pointer handlers for HUD to execute cleanly through its existing pipelines.
enum class Action : uint8_t {
    None = 0,
    Consumed,
    OpenOptions,
    OpenChatInput,
    SendChatAll,
    SendChatTeam,
    Hatch,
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
    bool view_only{false};
    bool chat_writable{true};
    bool is_on_team{false};
    std::string chat_input;
    bool chat_caret_visible{false};
    const std::vector<ChatItem>* chat_items{nullptr};
    bool status_visible{false};
    std::string status_text;
    bool menu_latched{false};
    bool modal_open{false};
    uint32_t now_ms{0};
    /// On-screen viewport width in CSS/window points (0 falls back to layout.canvas.w).
    int32_t viewport_css_w{0};
};

/// Column kind displayed in the in-game Tab / touch scorecard overlay.
enum class ScorePopoverColumnKind : uint8_t {
    Score = 0,   // PTS (Highest Score individual / combined team score)
    Kills,       // K (enemy_killed, or official 187 kill score in Kills187 mode)
    Deaths,      // D (friendly_lost)
    Ants,        // ANTS (living ants currently on the map)
    Hatches,     // HATCH / H (ants_hatched)
    Bombs,       // BOMB (bombs_planted)
    Fires,       // FIRE (fires_lit)
};

/// One right-aligned column in the in-game Tab scorecard overlay.
struct ScorePopoverColumn {
    ScorePopoverColumnKind kind{ScorePopoverColumnKind::Score};
    const char* header{""};
    int32_t right_x{0};
    int32_t width{0};
};

/// One formatted seat or allied Team subtotal row in the in-game Tab scorecard overlay.
struct ScorePopoverRow {
    static constexpr size_t kMaxColumns = 7u;

    uint8_t seat{0u};
    uint8_t group_index{0u};
    bool is_team_total{false};
    bool active{true};
    bool is_you{false};
    bool is_highlighted{false};
    bool stats_masked{false};
    std::string label;
    std::array<std::string, kMaxColumns> cells{};
    std::array<int64_t, kMaxColumns> values{};
    std::array<bool, kMaxColumns> cell_masked{};
    uint8_t cell_count{0u};
};

/// Computed columns, formatted stat rows, Fog-of-War masking, and pixel bounds for the
/// in-game Tab / touch scorecard overlay (single source of truth for rendering & tests).
struct ScorePopoverLayout {
    static constexpr size_t kMaxColumns = ScorePopoverRow::kMaxColumns;

    LayoutRect card{};
    std::string title;
    bool fog_masked{false};
    bool is_187{false};
    uint8_t column_count{0u};
    std::array<ScorePopoverColumn, kMaxColumns> columns{};
    int32_t name_x{0};
    int32_t name_max_w{0};
    int32_t primary_divider_x{-1};
    FontSize header_font{FontSize::Px10};
    FontSize cell_font{FontSize::Px12};
    int32_t header_h{20};
    int32_t allied_row_h{19};
    int32_t allied_foot_h{16};
    int32_t solo_row_h{21};
    int32_t group_gap{5};
    std::vector<ScorePopoverRow> rows{};
};

/// Computes responsive columns, live per-player and team-subtotal stats, Fog-of-War masking,
/// and non-overlapping pixel geometry for the in-game Tab / touch scorecard overlay.
ScorePopoverLayout compute_score_popover_layout(const IRenderer& renderer,
                                                const Layout& layout,
                                                const sim::WorldState& world,
                                                const RenderParams& params,
                                                const CustomTeamColors& custom,
                                                const ReplayDockState& replay_dock_state);

/// Renders the esports-glass live Tab / touch scorecard overlay directly below `layout.top_bar`.
void draw_score_popover(IRenderer& renderer,
                        const Layout& layout,
                        const sim::WorldState& world,
                        const RenderParams& params,
                        const CustomTeamColors& custom,
                        const ReplayDockState& replay_dock_state,
                        int8_t hovered_score_group);

/// Stateful controller & renderer for the modern floating 3D HUD.
class Hud3D {
public:
    static constexpr uint32_t kChatHideDelayMs = 8000u;
    static constexpr uint32_t kChatFadeDurationMs = 600u;

    Hud3D() = default;

    void reset_match_state() noexcept;
    void set_custom_team_colors(const CustomTeamColors& colors) noexcept {
        custom_team_colors_ = colors;
        replay_dock_.set_custom_team_colors(colors);
    }
    const CustomTeamColors& custom_team_colors() const noexcept { return custom_team_colors_; }
    void set_map_name(std::string name);
    const std::string& map_name() const noexcept { return map_name_; }
    /// Smooth opening fly-in entrance progress in [0, 1] (1 = fully settled in corners).
    void set_entrance_progress(float progress) noexcept { entrance_progress_ = std::clamp(progress, 0.0f, 1.0f); }
    float entrance_progress() const noexcept { return entrance_progress_; }

    /// Opens the LoL-style chat input bar (force_all=true for Shift+Enter All-chat; false defaults to Team when allied).
    void open_chat_input(uint32_t now_ms, bool force_all, bool is_on_team) noexcept;
    /// Closes the chat input bar immediately and returns focus to gameplay (feed follows normal fade/chip rules).
    void close_chat_input(uint32_t now_ms) noexcept;
    bool chat_input_open() const noexcept { return chat_input_open_; }

    /// Marks chat feed as actively used at now_ms (wakes auto-hidden feed immediately without forcing input open).
    void note_chat_activity(uint32_t now_ms) noexcept;

    /// Tracks inactivity for auto-hiding the 3D chat box (8.0s steady, 600ms fade -> compact corner chip).
    void sync_chat_activity(uint32_t now_ms,
                            size_t item_count,
                            uint32_t newest_posted_ms,
                            bool has_input) noexcept;

    /// Touch/Virtual-Gamepad UI hints from the web shell:
    ///   - touch_ui: drop desktop "[Enter]" hint text from the corner chat chip.
    ///   - virtual_pad: hide the bottom-left corner chat chip completely (covered by left thumbstick).
    void set_touch_ui(bool touch_on, bool vpad_on) noexcept {
        touch_ui_ = touch_on;
        virtual_pad_ = vpad_on;
        if (virtual_pad_) chip_hovered_ = false;
    }
    bool touch_ui() const noexcept { return touch_ui_; }
    bool virtual_pad() const noexcept { return virtual_pad_; }

    float chat_alpha() const noexcept { return chat_alpha_; }
    bool chat_auto_hidden() const noexcept { return chat_visible_ && !chat_input_open_ && chat_alpha_ <= 0.001f; }
    bool chat_chip_visible() const noexcept { return chat_auto_hidden() && !virtual_pad_; }
    bool chat_panel_active() const noexcept { return chat_visible_ && (chat_input_open_ || chat_alpha_ > 0.001f); }
    LayoutRect chat_interactive_rect() const noexcept {
        if (!chat_visible_) return LayoutRect{};
        if (chat_auto_hidden()) return virtual_pad_ ? LayoutRect{} : layout_.chat_chip;
        return layout_.chat_panel;
    }

    /// Recomputes layout geometry from layout + selection flags without requiring a live WorldState.
    void sync_layout_only(const ScreenLayout& screen,
                          int32_t map_w,
                          int32_t map_h,
                          uint8_t local_team,
                          bool chat_writable,
                          bool has_chat_entries,
                          bool has_selected_ants,
                          int32_t selected_base_team_id,
                          uint8_t roster_mask = 0x0Fu,
                          bool view_only = false) noexcept;

    /// Recomputes exact layout & panel visibility against the live simulation world.
    void sync_world(const ScreenLayout& screen,
                    const sim::WorldState& world,
                    uint8_t local_team,
                    uint32_t selected_ant_id,
                    const std::vector<uint32_t>& selected_ant_ids,
                    int32_t selected_base_team_id,
                    bool chat_writable,
                    bool has_chat_entries,
                    int32_t map_w,
                    int32_t map_h,
                    uint8_t roster_mask = 0x0Fu,
                    bool view_only = false) noexcept;

    const Layout& layout() const noexcept { return layout_; }
    LayoutRect minimap_rect_for_map(const ScreenLayout& screen, int32_t map_w, int32_t map_h) const noexcept;

    bool selection_visible() const noexcept { return selection_visible_; }
    bool hatch_visible() const noexcept { return hatch_visible_; }
    bool spectator_base_card_visible() const noexcept { return selection_visible_ && !hatch_visible_ && view_only_ && inspected_base_team_id_ >= 0; }
    int32_t inspected_base_team_id() const noexcept { return inspected_base_team_id_; }
    bool chat_visible() const noexcept { return chat_visible_; }

    /// Replay & Live Spectate unified 3D dock state & controls.
    void set_replay_dock_state(const ReplayDockState& state) noexcept;
    const ReplayDockState& replay_dock_state() const noexcept { return replay_dock_state_; }
    bool replay_dock_visible() const noexcept { return replay_dock_state_.visible; }
    const ReplayDock3D& replay_dock() const noexcept { return replay_dock_; }
    bool handle_replay_mouse_down(int32_t x, int32_t y, uint8_t button, ReplayDockCommand& out_cmd) noexcept;
    bool handle_replay_mouse_up(int32_t x, int32_t y, uint8_t button, ReplayDockCommand& out_cmd) noexcept;
    bool handle_replay_mouse_motion(int32_t x, int32_t y, ReplayDockCommand& out_cmd) noexcept;

    /// Active Enter-key channel target: defaults to Team when allied unless switched to All (e.g. Shift+Enter).
    bool chat_target_team(bool is_on_team) const noexcept {
        if (!is_on_team) return false;
        return chat_target_explicit_ ? chat_target_team_ : true;
    }

    bool shields_point(int32_t x, int32_t y) const noexcept {
        return layout_.shields_point(x, y, chat_visible_, selection_visible_, hatch_visible_,
                                     chat_auto_hidden(), replay_dock_state_.visible, !virtual_pad_);
    }
    /// Edge-scrolling shield check: non-interactive top-bar chrome (score pills / timer) never
    /// interrupts edge-scrolling at the top border, while the interactive Gear button and other
    /// floating panels pause edge-scrolling while hovered.
    bool shields_edge_scroll(int32_t x, int32_t y) const noexcept;

    bool is_any_button_pressed() const noexcept;
    void cancel_press() noexcept;
    void clear_hover() noexcept;
    void clear_score_hover() noexcept {
        scores_hovered_ = false;
        hovered_score_group_ = -1;
        score_tab_held_ = false;
        score_touch_open_ = false;
    }
    void set_score_tab_held(bool held) noexcept {
        score_tab_held_ = held;
        score_touch_open_ = false;
    }
    bool score_tab_held() const noexcept { return score_tab_held_; }
    void set_score_touch_open(bool open) noexcept { score_touch_open_ = open; }
    bool score_touch_open() const noexcept { return score_touch_open_; }
    bool is_score_popover_open() const noexcept { return score_tab_held_ || score_touch_open_; }
    bool is_scores_hovered() const noexcept { return scores_hovered_; }
    int8_t hovered_score_group() const noexcept { return hovered_score_group_; }

    Action handle_mouse_down(int32_t x,
                             int32_t y,
                             uint8_t button,
                             bool chat_writable,
                             bool is_on_team,
                             uint32_t eggs_now,
                             uint32_t now_ms,
                             bool from_touch = false) noexcept;

    Action handle_mouse_up(int32_t x,
                           int32_t y,
                           uint8_t button,
                           bool chat_writable,
                           bool is_on_team,
                           uint32_t eggs_now,
                           bool from_touch = false) noexcept;

    bool handle_mouse_motion(int32_t x, int32_t y) noexcept;

    void render(IRenderer& renderer,
                const sim::WorldState& world,
                const RenderParams& params,
                const std::function<void(const LayoutRect&)>& draw_radar_fn);

private:
    enum class Control : uint8_t {
        None = 0,
        Options,
        ChatAll,
        ChatTeam,
        Hatch,
        ScoresStrip,
    };

    void recompute_chat_alpha(uint32_t now_ms) noexcept;
    Control hit_control(int32_t x, int32_t y, bool chat_writable, bool is_on_team) const noexcept;
    LayoutRect control_rect(Control ctrl) const noexcept;

    Layout layout_{};
    std::string map_name_{"ANTS"};
    bool selection_visible_{false};
    bool hatch_visible_{false};
    bool view_only_{false};
    int32_t inspected_base_team_id_{-1};
    bool chat_visible_{true};
    bool chat_input_open_{false};
    bool chat_target_team_{false};
    bool chat_target_explicit_{false};
    bool chat_hovered_{false};
    bool chip_hovered_{false};
    bool touch_ui_{false};
    bool virtual_pad_{false};
    bool scores_hovered_{false};
    bool score_tab_held_{false};
    bool score_touch_open_{false};
    int8_t hovered_score_group_{-1};
    bool chat_activity_initialized_{false};
    bool chat_wake_pending_{false};
    Control hovered_{Control::None};
    Control pressed_{Control::None};
    uint8_t local_team_{0};
    std::array<uint8_t, 4> score_alliances_{255, 255, 255, 255};
    std::array<uint8_t, 4> score_alliance_masks_{0, 0, 0, 0};
    uint8_t score_roster_mask_{0x0Fu};
    uint8_t score_dropped_mask_{0u};
    uint32_t hatch_flash_until_ms_{0};
    uint32_t chat_last_activity_ms_{0};
    uint32_t chat_last_newest_ms_{0};
    uint32_t last_now_ms_{0};
    size_t chat_last_item_count_{0};
    float chat_alpha_{1.0f};
    float entrance_progress_{1.0f};
    ReplayDockState replay_dock_state_{};
    ReplayDock3D replay_dock_{};
    CustomTeamColors custom_team_colors_{};
};

}  // namespace hud_3d

}  // namespace ants::app
