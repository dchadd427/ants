#pragma once

// Modern 3-Column Dark-Glass 3D Map Selection ("MATCH SETUP") + Tabbed Room / Hub Chat.
// Active exclusively in 3D view; classic 2D MapSelectScreen stays 100% untouched for 2D/headless tests.
//
// Layout over smoothly dimmed live 3D perspective fly-over backdrop (Preview 3):
//   - Top header: "MATCH SETUP" (warm gold) + Lobby #N Public/Private pill, Room Code + Copy, leader Visibility
//     [Public | Private] toggle, top-right Discord profile pill, and "Back" button
//   - Left column (~26%): Map Browser Card (Original | Community | Extended tabs, live "Search maps..." filter,
//     scrollable map list with size badges 32x32 / 64x64 / 512x512, emerald active highlight)
//   - Center column (~42%): Stacked Map Preview Card above 2-Tab Chat Card ([Room Chat · Open] always open to
//     guests with local rate-limit cooldown toast | [Ants & Uncles] with unread badge & Discord guest lock)
//   - Right column (~29%): Match Settings Card with PLAYERS & BOTS (4 colored seat rows, Desktop/Web/Leader/Ready
//     badges, leader kick [x], 5-state lobby Seat Plan Open/Bot Easy/Medium/Hard/Closed), RULES (Mode, Teams FFA/2v2,
//     Time Limit, Fog of War with Fog+Bots mutual exclusion), readiness/starting banner, and emerald START MATCH button.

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

#include "ants_app/chat_rate_limiter.hpp"
#include "ants_app/hub_chat_panel_3d.hpp"
#include "ants_app/map_catalog_client.hpp"
#include "ants_app/map_preview.hpp"
#include "ants_app/map_select.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/start_menu.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_app/ui_transition.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_net/protocol.hpp"

namespace ants::app::ui_3d {

enum class MapCategory : uint8_t {
    Original = 0,
    Community = 1,
    Extended = 2
};

enum class MatchChatTab : uint8_t {
    Room = 0,
    Hub = 1
};

struct MapCatalogEntry {
    std::string filename;
    std::string full_path;       // empty when remote-only (.lvl not yet downloaded to disk)
    std::string display_name;
    std::string description;
    std::string thumb_url;       // optional validated same-origin PNG path from /maps/all
    uint64_t hash{0};            // FNV-1a 64 hash (from /maps/all or local file)
    uint64_t file_size{0};       // .lvl byte size
    uint32_t width{0};
    uint32_t height{0};
    uint32_t minutes{0};
    uint8_t player_count{4};
    bool is_extended{false};
    bool local_present{false};   // true when full_path exists on disk
    MapCategory category{MapCategory::Original};
};

struct RoomChatMessage {
    std::string sender;
    std::string text;
    uint8_t team{255};  // 0..3 team color, 255 = system/notice
    bool notice{false};
};

struct LobbySeatMeta {
    bool is_web{false};
    bool is_desktop{false};
    bool is_ready{false};
    bool needs_ready{false};
    bool is_leader{false};
    net::PlanKind plan{net::PlanKind::Open};
};

struct LobbyRoomMeta {
    bool lobby{false};
    bool starting{false};
    bool is_public{true};
    uint32_t lobby_number{0};
    std::string room_code;
    std::string room_title;
    uint8_t seat_teams{0};        // protocol 32: packed 2-bit per-seat teams (0=Solo, 1=Team 1, 2=Team 2)
    std::array<LobbySeatMeta, 4> seats{};
    std::string readiness_hint;
};

enum class MapSelect3DActionKind : uint8_t {
    None = 0,
    Back,
    StartMatch,
    SetReady,
    MapChanged,
    FogChanged,
    ModeChanged,
    SeatBotChanged,
    MoveSeat,
    SendChat,
    TeamsChanged,
    SeatPlanChanged,
    VisibilityChanged,
    KickSeat,
    CopyRoomCode,
    RoomTitleChanged,
    SendHubChat,
    SignInWithDiscord,
    SignOutDiscord,
    ReopenDiscordLogin,
    CancelDiscordLogin,
    CustomColorsChanged,
    LightingChanged
};

struct CustomColorSwatch {
    const char* name;
    assets::ColorRGBA color;
    const char* hex;
};

inline constexpr std::array<CustomColorSwatch, 8> kCustomColorSwatches = {{
    {"Royal Purple", assets::ColorRGBA{0x9B, 0x59, 0xB6, 255}, "#9B59B6"},
    {"Cyan",         assets::ColorRGBA{0x06, 0xB6, 0xD4, 255}, "#06B6D4"},
    {"Gold",         assets::ColorRGBA{0xF5, 0x9E, 0x0B, 255}, "#F59E0B"},
    {"Hot Pink",     assets::ColorRGBA{0xEC, 0x48, 0x99, 255}, "#EC4899"},
    {"Teal",         assets::ColorRGBA{0x14, 0xB8, 0xA6, 255}, "#14B8A6"},
    {"Tangerine",    assets::ColorRGBA{0xF9, 0x73, 0x16, 255}, "#F97316"},
    {"Lime",         assets::ColorRGBA{0x84, 0xCC, 0x16, 255}, "#84CC16"},
    {"Silver",       assets::ColorRGBA{0xCB, 0xD5, 0xE1, 255}, "#CBD5E1"},
}};

struct ColorPopoverLayout {
    LayoutRect card{};
    LayoutRect btn_close{};
    LayoutRect sv_box{};
    LayoutRect hue_bar{};
    std::array<LayoutRect, 8> swatches{};
    LayoutRect preview_swatch{};
    LayoutRect hex_input{};
    LayoutRect btn_reset{};
};

struct MapSelect3DAction {
    MapSelect3DActionKind kind{MapSelect3DActionKind::None};
    std::string text;   // map_path (StartMatch), filename (MapChanged), chat/hub line, room_title (RoomTitleChanged), or room_code (CopyRoomCode)
    bool flag{false};   // fog, visibility or desired readiness
    uint8_t seat{0};    // seat index (0..3)
    uint8_t value{0};   // game_mode (0/1), SeatChoice (0..3), PlanKind (0..4), packed seat_teams (TeamsChanged), or target seat (0..3)
};

/// Computed pixel geometry of the 3-column dark-glass Match Setup screen.
struct MapSelect3DLayout {
    LayoutRect canvas{};
    LayoutRect header_bar{};
    LayoutRect btn_back{};
    LayoutRect header_code_pill{};
    LayoutRect btn_copy_code{};
    LayoutRect btn_vis_public{};
    LayoutRect btn_vis_private{};

    // Left column: Map Browser Card
    LayoutRect left_card{};
    std::array<LayoutRect, 3> tab_rects{};
    LayoutRect search_box{};
    LayoutRect search_clear{};
    LayoutRect map_list{};
    LayoutRect map_scrollbar{};
    int32_t map_row_h{26};

    // Center column: Map Preview Card (+ optional lobby Room Title strip) + 2-Tab Chat Card
    LayoutRect preview_card{};
    LayoutRect room_title_box{};
    LayoutRect preview_well{};
    LayoutRect preview_well_lobby{};
    LayoutRect chat_card{};
    LayoutRect chat_pill_all{};
    LayoutRect chat_tab_room{};
    LayoutRect chat_tab_hub{};
    LayoutRect chat_hub_body{};
    LayoutRect chat_feed{};
    LayoutRect chat_rate_toast{};
    LayoutRect chat_input{};
    LayoutRect chat_send{};

    // Right column: Match Settings Card
    LayoutRect right_card{};
    std::array<LayoutRect, 4> seat_rows{};
    std::array<LayoutRect, 4> seat_pills{};
    std::array<LayoutRect, 4> seat_color_trays{};
    std::array<std::array<LayoutRect, 4>, 4> seat_color_dots{};  // [seat][target_color 0..3]
    std::array<LayoutRect, 4> seat_kick_btns{};
    std::array<LayoutRect, 4> seat_palette_btns{};
    LayoutRect rule_mode_row{};
    LayoutRect btn_mode_score{};
    LayoutRect btn_mode_187{};
    LayoutRect rule_teams_row{};
    LayoutRect btn_teams_ffa{};
    LayoutRect btn_teams_mode{};
    LayoutRect rule_team1_row{};
    std::array<LayoutRect, 4> team1_swatches{};
    LayoutRect rule_team2_row{};
    std::array<LayoutRect, 4> team2_swatches{};
    LayoutRect rule_time_row{};
    LayoutRect rule_fog_row{};
    LayoutRect btn_fog_on{};
    LayoutRect btn_fog_off{};
    LayoutRect rule_lighting_row{};
    LayoutRect btn_lighting{};
    LayoutRect lighting_menu_card{};
    std::array<LayoutRect, render3d::kLightingPresetCount> lighting_menu_rows{};
    LayoutRect notice_box{};
    LayoutRect btn_start{};

    static MapSelect3DLayout compute(int32_t canvas_w, int32_t canvas_h,
                                     bool teams_expanded = false,
                                     bool team1_full = false,
                                     bool team2_full = false) noexcept;
};

class MapSelect3D {
public:
    MapSelect3D() = default;

    /// Initializes map catalogs across Original, Community, and Extended directories.
    void init(const std::string& maps_dir,
              const std::string& data_root = std::string(),
              const std::string& community_dir_override = std::string(),
              const std::string& extended_dir_override = std::string());

    using ThumbResolver = std::function<std::string(const MapCatalogEntry& entry, bool high_priority)>;

    void set_data_root(std::string root) { data_root_ = std::move(root); }
    /// Sets the unified writable map cache directory (`--map-cache` or `<settings_dir>/maps_cache`) and scans any cached `.lvl` files.
    void set_map_cache_dir(std::string dir);
    /// Installs an async thumbnail resolver (backed by MapThumbFetcher) for HD 640x640 PNG previews.
    void set_thumb_resolver(ThumbResolver resolver) { thumb_resolver_ = std::move(resolver); }
    /// Merges remote `/maps/all` (or cached `catalog.json`) metadata without requiring `.lvl` files on disk.
    void merge_remote_catalog(const std::vector<RemoteMapInfo>& remote_maps, const std::string& cache_dir = {});
    /// Updates a catalog entry once an on-demand `.lvl` download lands on disk.
    void mark_local_map_cached(const std::string& filename, const std::string& full_path, uint64_t hash = 0);
    /// Resolves a local HD preview PNG path on disk (cached `thumbs/<hash>_640.png` or bundled `assets/ui_3d/map_previews_3d/`).
    std::string resolve_preview_png_path(const MapCatalogEntry& entry, bool high_priority) const;

    /// Called when entering AppState::MapSelect: resets scroll/focus and starts smooth panel slide-in.
    void enter(bool animate = true) noexcept;
    void trigger_transition(float direction = 1.0f) noexcept { transition_.trigger(direction); }
    void snap_transition() noexcept { transition_.snap_complete(); }
    const ScreenTransition& transition() const noexcept { return transition_; }

    /// Syncs dynamic match settings from Application / MapSelectScreen.
    void set_local_seat(uint8_t seat) noexcept { local_seat_ = seat < 4 ? seat : uint8_t{0}; }
    uint8_t local_seat() const noexcept { return local_seat_; }
    void set_player_name(std::string name) { player_name_ = std::move(name); }
    void set_room_view(const MapSelectScreen::RoomView& room);
    void set_room_slot_states(const std::array<net::SlotState, 4>& states) noexcept;
    bool receive_ready_reminder() noexcept;
    bool ready_pulsing() const noexcept { return clock_ms_ - ready_reminder_ms_ < 4500.0; }
    void set_lobby_room_meta(const LobbyRoomMeta& meta);
    const LobbyRoomMeta& lobby_room_meta() const noexcept { return lobby_meta_; }
    bool shows_color_picker(uint8_t seat) const noexcept;
    bool can_move_seat(uint8_t from, uint8_t to) const noexcept;
    bool can_kick_seat(uint8_t seat) const noexcept;
    void set_seat_choices(const std::array<SeatChoice, 4>& seats) noexcept { seat_choices_ = seats; }
    const std::array<SeatChoice, 4>& seat_choices() const noexcept { return seat_choices_; }
    void set_fog_of_war(bool on, bool explored = false) noexcept { fog_of_war_ = on; explored_start_ = on && explored; }
    bool explored_start() const noexcept { return explored_start_; }
    bool fog_of_war() const noexcept { return fog_of_war_; }
    void set_game_mode(uint8_t mode) noexcept { game_mode_ = mode; }
    uint8_t game_mode() const noexcept { return game_mode_; }
    void set_lighting_preset(render3d::LightingPreset preset) noexcept { lighting_preset_ = preset; }
    render3d::LightingPreset lighting_preset() const noexcept { return lighting_preset_; }
    bool is_lighting_menu_open() const noexcept { return lighting_menu_open_; }
    void close_lighting_menu() noexcept { lighting_menu_open_ = false; }
    void set_seat_teams(uint8_t packed) noexcept {
        seat_teams_ = sim::valid_seat_teams(packed) ? packed : uint8_t{0};
        lobby_meta_.seat_teams = seat_teams_;
        if (seat_teams_ != 0) teams_mode_expanded_ = true;
    }
    uint8_t seat_teams() const noexcept { return seat_teams_; }
    bool teams_mode_expanded() const noexcept { return teams_mode_expanded_; }
    void set_teams_mode_expanded(bool expanded) noexcept { teams_mode_expanded_ = expanded || (seat_teams_ != 0); }
    uint8_t active_roster_mask() const noexcept;
    void set_custom_colors(const CustomTeamColors& colors) noexcept;
    const CustomTeamColors& custom_colors() const noexcept { return custom_colors_; }
    bool can_edit_custom_colors() const noexcept;
    int32_t color_popover_seat() const noexcept { return color_popover_seat_; }
    bool is_color_popover_open() const noexcept { return color_popover_seat_ >= 0 && color_popover_seat_ < 4; }
    bool is_color_hex_focused() const noexcept { return focus_ == Focus::ColorHex && is_color_popover_open(); }
    const std::string& color_hex_input() const noexcept { return color_hex_input_; }
    float color_picker_hue() const noexcept { return picker_hue_; }
    float color_picker_sat() const noexcept { return picker_sat_; }
    float color_picker_val() const noexcept { return picker_val_; }
    void close_color_popover() noexcept;
    void set_clipboard_getter(std::function<std::string()> getter) { clipboard_get_ = std::move(getter); }
    MapSelect3DLayout current_layout(int32_t canvas_w, int32_t canvas_h) const noexcept;
    ColorPopoverLayout compute_color_popover_layout(const MapSelect3DLayout& lay, uint8_t seat) const noexcept;
    void set_room_title(const std::string& title);
    const std::string& room_title_input() const noexcept { return room_title_input_; }
    bool is_room_title_focused() const noexcept { return focus_ == Focus::RoomTitle; }
    /// Returns a debounced RoomTitleChanged action once the leader pauses typing for 500 ms.
    MapSelect3DAction take_pending_action();
    void set_locked(bool locked) noexcept {
        locked_ = locked;
        if (locked_) {
            close_color_popover();
            lighting_menu_open_ = false;
        }
    }
    bool is_locked() const noexcept { return locked_; }
    void set_notice(std::string text) { notice_ = std::move(text); }
    const std::string& notice() const noexcept { return notice_; }

    /// Enables the 2-tab chat card ([Room Chat · Open] | [Ants & Uncles]) and header Discord pill.
    void set_hub_enabled(bool enabled) noexcept { hub_enabled_ = enabled; }
    bool hub_enabled() const noexcept { return hub_enabled_; }
    MatchChatTab active_chat_tab() const noexcept { return chat_tab_; }
    void set_active_chat_tab(MatchChatTab tab) noexcept;

    /// Delegated Hub Chat & Discord state (plain data views decoupled from hub_client.hpp).
    HubChatPanel3D& hub_chat() noexcept { return hub_chat_; }
    const HubChatPanel3D& hub_chat() const noexcept { return hub_chat_; }
    void set_hub_account(const HubAccountView& account) {
        hub_enabled_ = true;
        hub_chat_.set_account(account);
    }
    void set_hub_messages(std::vector<HubChatLineView> messages, uint32_t live_count = 0u) {
        hub_chat_.set_messages(std::move(messages), chat_tab_ != MatchChatTab::Hub, live_count);
    }
    void append_hub_message(HubChatLineView message) {
        hub_chat_.append_message(std::move(message), chat_tab_ != MatchChatTab::Hub);
    }
    void set_hub_online_players(std::vector<HubOnlinePlayerView> players) { hub_chat_.set_online_players(std::move(players)); }
    void set_hub_online_count(uint32_t count) noexcept { hub_chat_.set_online_count(count); }
    void set_hub_login_modal(const HubLoginModalState& modal) {
        if (modal.open) hub_enabled_ = true;
        hub_chat_.set_login_modal(modal);
    }
    void note_hub_error(std::string_view code, uint32_t retry_after_ms = 0) {
        hub_chat_.note_server_error(code, retry_after_ms);
    }

    /// Replaces the displayed room chat feed (synced from NetGame::pregame_chat() when networked).
    void set_network_chat(std::vector<RoomChatMessage> messages);
    /// Appends a message to local offline room chat (used in Single Player).
    void append_local_chat(const std::string& sender, const std::string& text, uint8_t team = 0, bool notice = false);
    const std::vector<RoomChatMessage>& chat_messages() const noexcept {
        return room_.networked ? network_chat_ : local_chat_;
    }

    /// Category / Search / Selection accessors.
    MapCategory active_category() const noexcept { return category_; }
    void set_category(MapCategory cat);
    const std::string& search_query() const noexcept { return search_query_; }
    void set_search_query(const std::string& q);
    const std::vector<MapCatalogEntry>& entries_for(MapCategory cat) const noexcept;
    size_t filtered_count() const noexcept { return filtered_indices_.size(); }
    const MapCatalogEntry* selected_entry() const noexcept;
    const MapCatalogEntry* find_entry_by_filename(const std::string& filename) const noexcept;
    std::string selected_map_path() const;
    std::string selected_map_filename() const;
    bool select_by_filename(const std::string& filename);

    bool is_search_focused() const noexcept { return focus_ == Focus::Search; }
    bool is_chat_focused() const noexcept { return focus_ == Focus::Chat || focus_ == Focus::RoomTitle || (hub_enabled_ && chat_tab_ == MatchChatTab::Hub && hub_chat_.is_input_focused()); }
    const std::string& chat_input_text() const noexcept { return chat_input_; }

    /// Advances smooth animations and caret blink.
    void update(float dt_seconds) noexcept;

    /// Input handlers (pointer coordinates in picture space).
    void on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h);
    bool on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h);
    MapSelect3DAction on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h);
    void on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h);
    MapSelect3DAction on_key(SDL_Keycode key, uint16_t modifiers, bool repeat);
    void on_text(const std::string& text);

    /// Renders the complete 3-column dark-glass Match Setup screen.
    void render(IRenderer& renderer, const assets::AssetArchive& archive, int32_t canvas_w, int32_t canvas_h,
                bool has_live_backdrop = false);

    /// Fast LVL header reader (parses version, width, height, description in microseconds without allocating cells).
    static bool read_lvl_header_fast(const std::string& path, MapCatalogEntry& out);

private:
    enum class Focus : uint8_t { None = 0, Search, Chat, RoomTitle, ColorHex };
    enum class HitKind : uint8_t {
        None = 0,
        Back,
        CopyCode,
        VisPublic,
        VisPrivate,
        RoomTitleBox,
        Tab0, Tab1, Tab2,
        SearchBox,
        SearchClear,
        MapRow,
        ChatTabRoom,
        ChatTabHub,
        ChatInput,
        ChatSend,
        SeatRow0, SeatRow1, SeatRow2, SeatRow3,
        SeatColorDot,
        SeatKick,
        SeatPaletteBtn,
        ModeScore,
        Mode187,
        TeamsFfa,
        TeamsMode,
        Team1Swatch,
        Team2Swatch,
        FogOn,
        FogOff,
        LightingBtn,
        LightingOption,
        StartMatch,
        PopoverBody,
        PopoverClose,
        PopoverSvBox,
        PopoverHueBar,
        PopoverSwatch,
        PopoverHexInput,
        PopoverReset
    };

    struct HitTarget {
        HitKind kind{HitKind::None};
        int32_t row_index{-1};
        int32_t sub_index{-1};
        bool operator==(const HitTarget& o) const noexcept {
            return kind == o.kind && row_index == o.row_index && sub_index == o.sub_index;
        }
        bool operator!=(const HitTarget& o) const noexcept { return !(*this == o); }
    };

    bool leads_open_lobby() const noexcept { return !locked_ && !lobby_meta_.starting && leads_server_room() && lobby_meta_.lobby; }
    bool can_change_map() const noexcept { return !locked_ && !lobby_meta_.starting && (!room_.networked || room_.is_host || (leads_server_room() && lobby_meta_.lobby)); }
    bool can_change_rules() const noexcept { return !locked_ && !lobby_meta_.starting && (!room_.networked || room_.is_host || (leads_server_room() && lobby_meta_.lobby)); }
    bool can_change_lighting() const noexcept { return !locked_ && !lobby_meta_.starting; }
    MapSelect3DAction primary_action() const;
    bool can_toggle_ready() const noexcept {
        return is_guest() && lobby_meta_.lobby && !locked_ && !lobby_meta_.starting &&
               room_.my_seat < lobby_meta_.seats.size() && lobby_meta_.seats[room_.my_seat].needs_ready;
    }
    bool can_start_match() const noexcept { return !locked_ && !lobby_meta_.starting && (!room_.networked || room_.is_host || room_.leader); }
    bool is_guest() const noexcept { return room_.networked && !room_.is_host && !room_.leader; }
    bool leads_server_room() const noexcept { return room_.networked && !room_.is_host && room_.leader; }
    bool lobby_has_any_bot() const noexcept;
    net::SlotState effective_slot_state(uint8_t seat) const noexcept;
    bool is_occupied_human(uint8_t seat) const noexcept;
    bool is_fixed_bot_seat(uint8_t seat) const noexcept;
    LayoutRect effective_color_tray(uint8_t seat, const MapSelect3DLayout& lay) const noexcept;
    LayoutRect effective_color_dot(uint8_t seat, uint8_t target, const MapSelect3DLayout& lay) const noexcept;
    DiscordPillLayout compute_header_discord_pill(const MapSelect3DLayout& lay, const IRenderer* metrics = nullptr) const noexcept;
    static MapSelect3DAction translate_hub_action(const HubPanelAction& act);
    MapSelect3DAction submit_room_chat();

    void scan_directory(const std::string& dir, MapCategory default_cat, std::vector<MapCatalogEntry>& out,
                        std::vector<MapCatalogEntry>& extended_sink);
    void scan_cache_directory(const std::string& dir);
    void rebuild_filter() noexcept;
    void clamp_scroll(int32_t list_h, int32_t row_h) noexcept;
    void ensure_selected_visible(int32_t list_h, int32_t row_h) noexcept;
    HitTarget hit_test(int32_t x, int32_t y, const MapSelect3DLayout& lay) const noexcept;
    const MapPreview* preview_for(const MapCatalogEntry& entry, int32_t inner,
                                  IRenderer& renderer, const assets::AssetArchive& archive);
    unsigned team_member_count(uint8_t team_id) const noexcept;
    void open_color_popover(uint8_t seat);
    void sync_picker_hsv_from_color(assets::ColorRGBA color, bool keep_hue_if_gray) noexcept;
    void sync_picker_hsv_from_seat(uint8_t seat, bool keep_hue_if_gray) noexcept;
    void apply_picker_sv_at(int32_t x, int32_t y, const ColorPopoverLayout& pop);
    void apply_picker_hue_at(int32_t x, const ColorPopoverLayout& pop);
    bool apply_popover_hex_text(bool strict_commit, bool& changed_out);
    HitTarget hit_test_color_popover(int32_t x, int32_t y, const MapSelect3DLayout& lay) const noexcept;
    bool handle_color_popover_mouse_move(int32_t x, int32_t y, const MapSelect3DLayout& lay);
    bool handle_color_popover_mouse_down(int32_t x, int32_t y, const MapSelect3DLayout& lay);
    bool handle_color_popover_drag_end(const HitTarget& was, int32_t x, int32_t y,
                                       const MapSelect3DLayout& lay, MapSelect3DAction& out_act);
    bool handle_color_popover_mouse_up(const HitTarget& now, MapSelect3DAction& out_act);
    bool handle_color_popover_key(SDL_Keycode key, uint16_t modifiers, bool repeat, MapSelect3DAction& out_act);
    bool handle_color_popover_text(const std::string& text);
    void render_color_popover(IRenderer& renderer, const MapSelect3DLayout& lay, bool caret_on) const;
    static void draw_lock_icon(IRenderer& renderer, int32_t x, int32_t y, assets::ColorRGBA color);
    static void draw_palette_button(IRenderer& renderer, const LayoutRect& r, uint8_t seat,
                                    const CustomTeamColors& custom, bool active, bool hovered, bool pressed);
    static std::string seat_short_badge(uint8_t seat, const CustomTeamColors& custom);
    static std::string format_teams_summary_banner(uint8_t shown_teams, uint8_t active_mask,
                                                   const CustomTeamColors& custom);
    static std::string format_color_hex_upper(assets::ColorRGBA c);
    static std::string describe_active_swatch_label(uint8_t seat, const CustomTeamColors& custom);

    std::string data_root_;
    std::string map_cache_dir_;
    ThumbResolver thumb_resolver_;
    std::array<std::vector<MapCatalogEntry>, 3> catalogs_{};
    MapCategory category_{MapCategory::Original};
    std::string search_query_;
    std::vector<size_t> filtered_indices_;
    int32_t selected_filtered_{0};
    std::string selected_full_path_;
    std::string selected_filename_lower_;
    int32_t scroll_px_{0};
    int32_t last_list_h_{240};
    int32_t last_row_h_{26};

    uint8_t local_seat_{0};
    std::string player_name_{"Player"};
    MapSelectScreen::RoomView room_{};
    LobbyRoomMeta lobby_meta_{};
    std::array<net::SlotState, 4> room_slot_states_{};
    bool has_room_slot_states_{false};
    std::array<SeatChoice, 4> seat_choices_{SeatChoice::Empty, SeatChoice::Empty, SeatChoice::Empty, SeatChoice::Empty};
    uint8_t seat_teams_{0};
    bool teams_mode_expanded_{false};
    CustomTeamColors custom_colors_{};
    int32_t color_popover_seat_{-1};
    std::string color_hex_input_;
    bool color_hex_select_all_{false};
    bool color_hex_invalid_{false};
    bool custom_colors_dirty_{false};
    float picker_hue_{0.0f};
    float picker_sat_{1.0f};
    float picker_val_{1.0f};
    bool picker_drag_changed_{false};
    std::function<std::string()> clipboard_get_;
    std::string room_title_input_;
    bool room_title_dirty_{false};
    float room_title_debounce_sec_{0.0f};
    bool explored_start_{false};
    bool fog_of_war_{false};
    uint8_t game_mode_{0};
    render3d::LightingPreset lighting_preset_{render3d::LightingPreset::Day};
    bool lighting_menu_open_{false};
    bool locked_{false};
    std::string notice_;
    double copy_feedback_until_ms_{0.0};

    bool hub_enabled_{false};
    MatchChatTab chat_tab_{MatchChatTab::Room};
    HubChatPanel3D hub_chat_{};
    ChatRateLimiter room_rate_limiter_{ChatRateProfile::RoomOrMatch};

    std::vector<RoomChatMessage> local_chat_;
    std::vector<RoomChatMessage> network_chat_;
    std::string chat_input_;

    Focus focus_{Focus::None};
    bool swallow_t_char_{false};
    HitTarget hovered_{};
    HitTarget pressed_{};

    ScreenTransition transition_{};
    static constexpr double kReminderCooldownMs = 8000.0;
    double ready_reminder_ms_{-kReminderCooldownMs};
    double clock_ms_{0.0};
    float pulse_sec_{0.0f};
    float start_glow_{0.0f};

    struct PreviewCacheEntry {
        std::string path;
        int32_t inner{0};
        uint32_t minutes{0};
        uint8_t players{4};
        MapPreview preview;
    };
    std::vector<PreviewCacheEntry> previews_;
    static constexpr size_t kMaxPreviews = 24;
};

}  // namespace ants::app::ui_3d
