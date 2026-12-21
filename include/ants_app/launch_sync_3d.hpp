#pragma once

// Locked 3D Launch-Sync Screen ("WAITING FOR PLAYERS TO CONNECT...").
// Shown in 3D view whenever a multiplayer match is launching from the unified Electron/Web Lobby
// (`--launch-sync` or external lobby handoff) or while a lobby room is in its locked `starting` /
// `Loading` barrier. Replaces the editable 3-column Match Setup screen completely so players see
// the locked map/rules and live per-seat Connected/Loading status with zero ability to mutate
// map, bots, seats, rules, teams, colony colors, or ambience mid-launch.

#include <array>
#include <cstdint>
#include <string>

#if defined(__has_include)
  #if __has_include(<SDL.h>)
    #include <SDL.h>
  #elif __has_include(<SDL2/SDL.h>)
    #include <SDL2/SDL.h>
  #endif
#else
  #include <SDL2/SDL.h>
#endif

#include "ants_app/map_preview.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_app/ui_transition.hpp"
#include "ants_assets/asset_archive.hpp"

namespace ants::app::ui_3d {

enum class LaunchSeatStatus : uint8_t {
    Empty = 0,
    Closed = 1,
    BotReady = 2,
    Loading = 3,
    Connected = 4
};

struct LaunchSyncSeatView {
    uint8_t seat{0};
    std::string name;
    LaunchSeatStatus status{LaunchSeatStatus::Empty};
    bool is_local{false};
    bool is_web{false};
    bool is_desktop{false};
    bool is_leader{false};
    uint8_t team{0};       // 0 = Solo/FFA, 1 = Team 1, 2 = Team 2
    int32_t ping_ms{-1};   // -1 when unmeasured
    uint8_t progress{0};
};

enum class LaunchSyncStage : uint8_t {
    Connecting = 0,
    WaitingForPlayers = 1,
    LoadingMatch = 2,
    Cancelled = 3,
    Failed = 4
};

struct LaunchSyncView {
    LaunchSyncStage stage{LaunchSyncStage::Connecting};
    std::string room_code;
    std::string room_title;
    uint32_t lobby_number{0};
    bool is_public{false};
    std::string map_filename;
    std::string map_title;
    std::string map_full_path;
    std::string map_preview_png;
    uint32_t map_width{0};
    uint32_t map_height{0};
    uint32_t map_minutes{12};
    uint8_t game_mode{0};
    bool fog_of_war{false};
    uint8_t seat_teams{0};
    render3d::LightingPreset lighting_preset{render3d::LightingPreset::Day};
    CustomTeamColors custom_colors{};
    std::array<LaunchSyncSeatView, 4> seats{};
    std::string status_detail;
    bool from_external_lobby{false};
};

/// The ONLY action LaunchSync3D can ever emit is returning to the lobby (no mutation actions exist).
enum class LaunchSyncAction : uint8_t {
    None = 0,
    BackToLobby = 1
};

/// Computed pixel geometry of the centered dark-glass Launch-Sync card.
struct LaunchSync3DLayout {
    LayoutRect canvas{};
    LayoutRect card{};
    LayoutRect progress_bar{};
    LayoutRect header_bar{};
    LayoutRect left_col{};
    LayoutRect preview_well{};
    std::array<LayoutRect, 4> rule_rows{};
    LayoutRect right_col{};
    LayoutRect seats_header{};
    std::array<LayoutRect, 4> seat_rows{};
    LayoutRect footer_bar{};
    LayoutRect btn_back{};

    static LaunchSync3DLayout compute(int32_t canvas_w, int32_t canvas_h) noexcept;
};

class LaunchSync3D {
public:
    LaunchSync3D() = default;

    void enter(bool animate = true) noexcept;
    void set_view(const LaunchSyncView& view);
    const LaunchSyncView& view() const noexcept { return view_; }

    void update(float dt_seconds) noexcept;

    /// Input handlers: only the Back to Lobby button (and Esc key) responds; all other clicks/keys are no-ops.
    void on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) noexcept;
    bool on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) noexcept;
    LaunchSyncAction on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) noexcept;
    LaunchSyncAction on_key(SDL_Keycode key, uint16_t modifiers, bool repeat) noexcept;

    void render(IRenderer& renderer, const assets::AssetArchive& archive, int32_t canvas_w, int32_t canvas_h,
                bool has_live_backdrop = false);

    /// Counts connected human players and total human players across all 4 seats.
    static void count_human_progress(const LaunchSyncView& view, uint32_t& connected_out, uint32_t& total_out) noexcept;
    /// Formats a clean uppercase map title from a filename or path (e.g. "TREASURE.LVL" -> "TREASURE").
    static std::string format_map_title(const std::string& map_file);

private:
    const MapPreview* ensure_preview(const std::string& path, int32_t inner,
                                     IRenderer& renderer, const assets::AssetArchive& archive);

    LaunchSyncView view_{};
    ScreenTransition transition_{};
    float clock_sec_{0.0f};
    bool back_hovered_{false};
    bool back_pressed_{false};

    std::string cached_preview_path_;
    int32_t cached_preview_inner_{0};
    MapPreview cached_preview_{};
};

}  // namespace ants::app::ui_3d
