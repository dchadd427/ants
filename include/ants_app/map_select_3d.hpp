#pragma once

// Modern 3-Column Dark-Glass 3D Map Selection ("MATCH SETUP") + Dedicated Room Chat.
// Active exclusively in 3D view; classic 2D MapSelectScreen stays 100% untouched for 2D/headless tests.
//
// Layout over smoothly dimmed live 3D perspective fly-over backdrop:
//   - Top header: "MATCH SETUP" (warm gold) + breadcrumb ("Single Player" / "Room Lobby") + "Back" button top-right
//   - Left column (~26%): Map Browser Card (Original | Community | Extended tabs, live "Search maps..." filter,
//     scrollable map list with size badges 32x32 / 64x64 / 512x512, emerald active highlight)
//   - Center column (~42%): Stacked Map Preview Card (live preview + gold map title + dimensions/player count)
//     above dedicated ROOM CHAT Card (message feed, [All] pill, "Type a message..." input, "Send" button)
//   - Right column (~29%): Match Settings Card with PLAYERS & BOTS (4 colored seat rows Green/Red/Blue/Black,
//     clickable Off / Bot Easy / Bot Medium / Bot Hard for open/bot seats), RULES (Mode: Highest Score | 187 Kills,
//     Time Limit, Fog of War: On | Off -- NO 2D Classic toggle!), and glowing emerald START MATCH button.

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

#include "ants_app/map_preview.hpp"
#include "ants_app/map_select.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/start_menu.hpp"
#include "ants_app/ui_transition.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_net/protocol.hpp"

namespace ants::app::ui_3d {

enum class MapCategory : uint8_t {
    Original = 0,
    Community = 1,
    Extended = 2
};

struct MapCatalogEntry {
    std::string filename;
    std::string full_path;
    std::string display_name;
    std::string description;
    uint32_t width{0};
    uint32_t height{0};
    uint32_t minutes{0};
    uint8_t player_count{4};
    bool is_extended{false};
    MapCategory category{MapCategory::Original};
};

struct RoomChatMessage {
    std::string sender;
    std::string text;
    uint8_t team{255};  // 0..3 team color, 255 = system/notice
    bool notice{false};
};

enum class MapSelect3DActionKind : uint8_t {
    None = 0,
    Back,
    StartMatch,
    MapChanged,
    FogChanged,
    ModeChanged,
    SeatBotChanged,
    MoveSeat,
    SendChat
};

struct MapSelect3DAction {
    MapSelect3DActionKind kind{MapSelect3DActionKind::None};
    std::string text;           // map_path (StartMatch), filename (MapChanged), chat line (SendChat)
    bool flag{false};           // fog on/off
    uint8_t seat{0};            // seat index (0..3)
    uint8_t value{0};           // game_mode (0/1), SeatChoice (0..3), or target seat (0..3) for MoveSeat
};

/// Computed pixel geometry of the 3-column dark-glass Match Setup screen.
struct MapSelect3DLayout {
    LayoutRect canvas{};
    LayoutRect header_bar{};
    LayoutRect btn_back{};

    // Left column: Map Browser Card
    LayoutRect left_card{};
    std::array<LayoutRect, 3> tab_rects{};
    LayoutRect search_box{};
    LayoutRect search_clear{};
    LayoutRect map_list{};
    LayoutRect map_scrollbar{};
    int32_t map_row_h{26};

    // Center column: Map Preview Card + Room Chat Card
    LayoutRect preview_card{};
    LayoutRect preview_well{};
    LayoutRect chat_card{};
    LayoutRect chat_pill_all{};
    LayoutRect chat_feed{};
    LayoutRect chat_input{};
    LayoutRect chat_send{};

    // Right column: Match Settings Card
    LayoutRect right_card{};
    std::array<LayoutRect, 4> seat_rows{};
    std::array<LayoutRect, 4> seat_pills{};
    std::array<LayoutRect, 4> seat_color_trays{};
    std::array<std::array<LayoutRect, 4>, 4> seat_color_dots{};  // [seat][target_color 0..3]
    LayoutRect rule_mode_row{};
    LayoutRect btn_mode_score{};
    LayoutRect btn_mode_187{};
    LayoutRect rule_time_row{};
    LayoutRect rule_fog_row{};
    LayoutRect btn_fog_on{};
    LayoutRect btn_fog_off{};
    LayoutRect notice_box{};
    LayoutRect btn_start{};

    static MapSelect3DLayout compute(int32_t canvas_w, int32_t canvas_h) noexcept;
};

class MapSelect3D {
public:
    MapSelect3D() = default;

    /// Initializes map catalogs across Original (`maps_dir`), Community (`community_dir`), and Extended (`extended_dir` + extended maps).
    void init(const std::string& maps_dir,
              const std::string& data_root = std::string(),
              const std::string& community_dir_override = std::string(),
              const std::string& extended_dir_override = std::string());

    void set_data_root(std::string root) { data_root_ = std::move(root); }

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
    bool shows_color_picker(uint8_t seat) const noexcept;
    bool can_move_seat(uint8_t from, uint8_t to) const noexcept;
    void set_seat_choices(const std::array<SeatChoice, 4>& seats) noexcept { seat_choices_ = seats; }
    const std::array<SeatChoice, 4>& seat_choices() const noexcept { return seat_choices_; }
    void set_fog_of_war(bool on) noexcept { fog_of_war_ = on; }
    bool fog_of_war() const noexcept { return fog_of_war_; }
    void set_game_mode(uint8_t mode) noexcept { game_mode_ = mode; }
    uint8_t game_mode() const noexcept { return game_mode_; }
    void set_locked(bool locked) noexcept { locked_ = locked; }
    bool is_locked() const noexcept { return locked_; }
    void set_notice(std::string text) { notice_ = std::move(text); }
    const std::string& notice() const noexcept { return notice_; }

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
    std::string selected_map_path() const;
    std::string selected_map_filename() const;
    bool select_by_filename(const std::string& filename);

    bool is_search_focused() const noexcept { return focus_ == Focus::Search; }
    bool is_chat_focused() const noexcept { return focus_ == Focus::Chat; }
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
    /// When `has_live_backdrop` is true, renders a crisp dark vignette over the live 3D world behind the cards.
    void render(IRenderer& renderer, const assets::AssetArchive& archive, int32_t canvas_w, int32_t canvas_h,
                bool has_live_backdrop = false);

    /// Fast LVL header reader (parses version, width, height, description in microseconds without allocating cells).
    static bool read_lvl_header_fast(const std::string& path, MapCatalogEntry& out);

private:
    enum class Focus : uint8_t { None = 0, Search, Chat };
    enum class HitKind : uint8_t {
        None = 0,
        Back,
        Tab0, Tab1, Tab2,
        SearchBox,
        SearchClear,
        MapRow,
        ChatInput,
        ChatSend,
        SeatRow0, SeatRow1, SeatRow2, SeatRow3,
        SeatColorDot,
        ModeScore,
        Mode187,
        FogOn,
        FogOff,
        StartMatch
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

    bool can_change_map() const noexcept { return !locked_ && (!room_.networked || room_.is_host); }
    bool can_change_rules() const noexcept { return !locked_ && (!room_.networked || room_.is_host); }
    bool can_start_match() const noexcept { return !locked_ && (!room_.networked || room_.is_host || room_.leader); }
    bool is_guest() const noexcept { return room_.networked && !room_.is_host && !room_.leader; }
    bool leads_server_room() const noexcept { return room_.networked && !room_.is_host && room_.leader; }
    net::SlotState effective_slot_state(uint8_t seat) const noexcept;
    bool is_occupied_human(uint8_t seat) const noexcept;
    bool is_fixed_bot_seat(uint8_t seat) const noexcept;

    void scan_directory(const std::string& dir, MapCategory default_cat, std::vector<MapCatalogEntry>& out,
                        std::vector<MapCatalogEntry>& extended_sink);
    void rebuild_filter() noexcept;
    void clamp_scroll(int32_t list_h, int32_t row_h) noexcept;
    void ensure_selected_visible(int32_t list_h, int32_t row_h) noexcept;
    HitTarget hit_test(int32_t x, int32_t y, const MapSelect3DLayout& lay) const noexcept;
    const MapPreview* preview_for(const MapCatalogEntry& entry, int32_t inner,
                                  IRenderer& renderer, const assets::AssetArchive& archive);

    std::string data_root_;
    std::array<std::vector<MapCatalogEntry>, 3> catalogs_{};
    MapCategory category_{MapCategory::Original};
    std::string search_query_;
    std::vector<size_t> filtered_indices_;
    int32_t selected_filtered_{0};
    std::string selected_full_path_;
    int32_t scroll_px_{0};
    int32_t last_list_h_{240};
    int32_t last_row_h_{26};

    uint8_t local_seat_{0};
    std::string player_name_{"Player"};
    MapSelectScreen::RoomView room_{};
    std::array<net::SlotState, 4> room_slot_states_{};
    bool has_room_slot_states_{false};
    std::array<SeatChoice, 4> seat_choices_{SeatChoice::Empty, SeatChoice::Medium, SeatChoice::Empty, SeatChoice::Empty};
    bool fog_of_war_{false};
    uint8_t game_mode_{0};
    bool locked_{false};
    std::string notice_;

    std::vector<RoomChatMessage> local_chat_;
    std::vector<RoomChatMessage> network_chat_;
    std::string chat_input_;

    Focus focus_{Focus::None};
    bool swallow_t_char_{false};
    HitTarget hovered_{};
    HitTarget pressed_{};

    ScreenTransition transition_{};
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
