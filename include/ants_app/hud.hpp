#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <deque>
#include <array>
#include <functional>
#include <optional>
#include <utility>

#include "ants_assets/asset_archive.hpp"
#include "ants_sim/game_strings.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/countdown_card.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/health_marks.hpp"
#include "ants_app/hotkeys.hpp"
#include "ants_app/hud_3d.hpp"
#include "ants_app/edge_scroll.hpp"
#include "ants_app/group_special_queue.hpp"
#include "ants_app/options_state.hpp"
#include "ants_app/screen_button.hpp"
#include "ants_app/screen_controls.hpp"
#include "ants_app/pedestal.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/shell_layout.hpp"
#include "ants_app/attack_alerts.hpp"
#include "ants_app/status_line.hpp"
#include "ants_app/tactical_ping.hpp"

namespace ants::app {

/// The Classic 2D look's corner with the Fullscreen button: the original's three buttons stand 8 pixels further left, the plate under their old places is laid again from the plate's own end columns, and
/// the new button is made of the original's Quit button (its two ends) with a drawn picture on it. Everything is cut from the original's own sprites, once.
class ClassicCorner {
public:
    static constexpr int32_t kShift = 8;                              // how far the three buttons moved left
    static constexpr int32_t kButtonW = 20;                           // the new button's picture
    static constexpr int32_t kButtonH = 23;
    static constexpr int32_t kRight = 619;                            // the new button's left edge when the picture is 640 wide (it follows the right edge)
    static constexpr int32_t kPlateLeft = 469;                        // the plate's left edge at 640 (the same distance from the right edge)
    /// False when the archive lacks one of the sprites
    bool build(const assets::AssetArchive& assets);
    bool ready() const noexcept { return ready_; }
    /// The plate that covers the old places of the three buttons, to be drawn at (layout.right(kPlateLeft), 7) for the picture's layout
    int32_t plate_w() const noexcept { return plate_w_; }
    const std::vector<uint8_t>& plate() const noexcept { return plate_; }
    /// The new button: state 0 up, 1 hover, 2 pressed; `leave` the picture of leaving fullscreen
    const std::vector<uint8_t>& button(int state, bool leave) const noexcept { return buttons_[(leave ? 3 : 0) + static_cast<size_t>(state)]; }
private:
    bool ready_{false};
    int32_t plate_w_{0};
    std::vector<uint8_t> plate_;
    std::array<std::vector<uint8_t>, 6> buttons_;
};


/**
 * @brief Interactive button state descriptor.
 */
struct UIButton {
    int32_t x{0};
    int32_t y{0};
    int32_t w{0};
    int32_t h{0};
    bool is_pressed{false};
    bool is_active{false}; // Highlighted when mode is armed
    bool is_hovered{false};

    bool contains(int32_t px, int32_t py) const noexcept {
        return px >= x && px < (x + w) && py >= y && py < (y + h);
    }
};

/**
 * @brief Master In-Game HUD subsystem for Ants Remake.
 */
class HUD {
public:
    // The CLASSIC picture's numbers (the original's 640x480 screen; the HUD itself works in the layout it was given, see set_layout below).
    // Where the map view is drawn on the virtual 640x480 screen (docs 5.44: the original's view is (16, 21) - (458, 461), see MAP_LEFT .. below)
    static constexpr int32_t PLAYFIELD_X       = ScreenLayout::kClassicViewX;
    static constexpr int32_t PLAYFIELD_Y       = ScreenLayout::kClassicViewY;

    // The map view rectangle of the original (0x1026d6a), half-open: pointers outside it are a plain arrow and pedestals fire on presses there
    static constexpr int32_t MAP_LEFT   = 16;
    static constexpr int32_t MAP_TOP    = 21;
    static constexpr int32_t MAP_RIGHT  = 458;
    static constexpr int32_t MAP_BOTTOM = 461;
    static constexpr bool in_map_rect(int32_t x, int32_t y) noexcept { return x >= MAP_LEFT && x < MAP_RIGHT && y >= MAP_TOP && y < MAP_BOTTOM; }
    /// The minimap (480, 35) - (599, 126)
    static constexpr bool in_minimap_rect(int32_t x, int32_t y) noexcept { return x >= 480 && x < 599 && y >= 35 && y < 126; }


    HUD();
    ~HUD() = default;
    HUD(const HUD&) = delete;                     // the windows' callbacks point into their HUD
    HUD& operator=(const HUD&) = delete;

    /// The geometry of the picture that the HUD works in (screen_layout.hpp; the original's 640 x 480 until it is told otherwise). Every rectangle that used to be a number of the
    /// original's screen is placed from it by ONE function (apply_layout), which `init` (so every new match) and `set_layout` both run: a layout that was set earlier is not lost
    /// when the next match resets the HUD. The map view, the minimap, the chat log, the top bar's buttons, the pedestals, the [All] / [Team] buttons, the score slots, the status
    /// line and the chat input follow it, and so do the pointer's zones (over_map, over_minimap, in_chat_view). The dialogs (quit, alliance, the "get ready" modal) and the page (the
    /// quick help) are pictures of the original's screen with their own numbers: render() draws them moved by layout().modal_offset() / quick_help_offset() (IRenderer::set_origin: over
    /// the map view, the rest of the HUD visible around them) and the pointer handlers take the pointer back to those numbers.
    void set_layout(const ScreenLayout& layout);
    const ScreenLayout& layout() const noexcept { return layout_; }
    /// The map view and the minimap of the layout (a press there goes to the map / the minimap): in_map_rect and in_minimap_rect are the original's, these follow the layout
    bool over_map(int32_t x, int32_t y) const noexcept {
        if (!layout_.view().contains(x, y)) return false;
        if (modern_3d_hud_ && hud_3d_.shields_point(x, y)) return false;
        return true;
    }
    /// The point is on the map's ground: in the view, and not on the black around a map that is smaller than the view (the camera's origin is negative there). Nothing on the black
    /// acts: no order, no selection, no marker; the pointer over it is the plain arrow.
    bool over_ground(int32_t x, int32_t y, const ViewportCamera& camera, const sim::Grid& grid) const noexcept;
    /// Where the numbers of the open window (the quick help) are moved to in this picture: layout().quick_help_offset(), (0, 0) in the original's own picture. Every pointer handler,
    /// the 50 ms poll of update() and the drawing use this one place.
    LayoutPoint open_window_offset() const noexcept { return layout_.quick_help_offset(); }
    LayoutRect minimap_rect_for_map(int32_t cols, int32_t rows) const noexcept {
        if (modern_3d_hud_) return hud_3d_.minimap_rect_for_map(layout_, cols, rows);
        return layout_.minimap_for_map(cols, rows);
    }
    LayoutRect minimap_rect() const noexcept { return minimap_rect_for_map(static_cast<int32_t>(radar_map_w_), static_cast<int32_t>(radar_map_h_)); }
    void pan_camera_to_minimap(ViewportCamera& camera, uint32_t map_w, uint32_t map_h, int32_t x, int32_t y) noexcept;
    bool over_minimap(int32_t x, int32_t y) const noexcept { return minimap_rect().contains(x, y); }

    /// Enables or disables the modern floating 3D HUD (2D Classic always keeps this false).
    void set_modern_3d_hud(bool on);
    bool modern_3d_hud() const noexcept { return modern_3d_hud_; }
    void set_map_name(const std::string& name) { hud_3d_.set_map_name(name); }
    const std::string& map_name() const noexcept { return hud_3d_.map_name(); }
    void set_hud_3d_entrance_progress(float progress) noexcept { hud_3d_.set_entrance_progress(progress); }
    void set_viewport_css_width(int32_t css_w) noexcept { viewport_css_w_ = css_w; }
    void set_pointer_is_touch(bool is_touch) noexcept { pointer_is_touch_ = is_touch; }
    bool pointer_is_touch() const noexcept { return pointer_is_touch_; }
    const hud_3d::Hud3D& hud_3d() const noexcept { return hud_3d_; }
    hud_3d::Hud3D& hud_3d() noexcept { return hud_3d_; }
    void set_replay_dock_state(const hud_3d::ReplayDockState& state) noexcept {
        hud_3d_.set_replay_dock_state(state);
        sync_hud_3d_layout();
    }
    void set_on_replay_dock_command(std::function<void(const hud_3d::ReplayDockCommand&)> cb) {
        on_replay_dock_command_ = std::move(cb);
    }
    void set_custom_team_colors(const CustomTeamColors& colors) noexcept {
        custom_team_colors_ = colors;
        hud_3d_.set_custom_team_colors(colors);
        radar_3d_cache_w_ = 0;
        radar_3d_frame_valid_ = false;
    }
    const CustomTeamColors& custom_team_colors() const noexcept { return custom_team_colors_; }
    /// The rectangles that the layout places (for the widescreen work and the tests); the pedestal buttons are the pedestal slots' rectangles too
    const UIButton& help_button() const noexcept { return help_button_; }
    const UIButton& options_button() const noexcept { return options_button_; }
    const UIButton& quit_button() const noexcept { return quit_button_; }
    const UIButton& stop_button() const noexcept { return stop_button_; }
    const UIButton& send_to_button() const noexcept { return send_to_button_; }
    const UIButton& team_button() const noexcept { return team_button_; }
    const UIButton& hatch_button() const noexcept { return hatch_button_; }
    const UIButton& team_up_button() const noexcept { return team_up_button_; }
    const UIButton& quit_yes_button() const noexcept { return yes_button_; }
    const UIButton& quit_no_button() const noexcept { return no_button_; }

    // Test hook: replaces the millisecond clock used by the pedestal transitions
    void set_ticks_function(uint32_t (*fn)()) noexcept { ticks_fn_ = fn; }

    /// `announce` false: no start news (the "Welcome" status text and the news flash "Game started!"): the screen of a match that this machine rejoins, which is not starting
    void init(uint8_t local_player_id = 0, bool announce = true);
    uint8_t local_player_id() const noexcept { return local_player_id_; }       // the seat that init() was given (the tests ask what a screen was left with)
    /// Lightweight spectator POV switch for replays / live spectate: updates the HUD & minimap
    /// perspective team without resetting chat history, replay dock state, or camera position.
    void set_spectator_pov_team(uint8_t team_id) noexcept {
        if (team_id < 4u && local_player_id_ != team_id) {
            local_player_id_ = team_id;
            radar_3d_frame_valid_ = false;
        }
    }
    void reset(bool announce = true);

    // Per-tick / per-frame update
    void update(const sim::WorldState& world, uint32_t delta_ticks);
    /// The engine's news since the last call. `replayed`: they come from a stretch of the match that was run without a picture (a catch-up): the status line is for the moment and says none of it; the
    /// chat log's news flashes are history and are kept.
    void poll_sim_events(sim::SimulationEngine& sim, bool replayed = false, std::vector<sim::NewsEvent>* captured_out = nullptr);
    /// A note after the text of a news event: called for every event that this player sees (the engine's own texts are never changed); a text that comes back is added to the chat log as one more
    /// News Flash, with the time of the event, right after the event's own text. The application uses it to say why a bot declined an invitation to team up.
    void set_news_note(std::function<std::string(const sim::NewsEvent&)> note) { news_note_ = std::move(note); }

    // Rendering pipeline
    void render(IRenderer& renderer, const assets::AssetArchive& assets,
                const sim::WorldState& world, const ViewportCamera& camera);

    /// The frame of the match screen alone (what render() draws first, after the panel's fill): the 14 pieces of the animation uishell, last stored piece first, each placed by its
    /// anchor in the layout's picture and the stretched ones in parts around one repeated line (shell_layout.hpp). In the original's own picture each is one plain copy at its place.
    void render_shell(IRenderer& renderer, const assets::AssetArchive& assets);

    /// The Fullscreen button right of Quit (docs/VIEW_AND_HUD.md, "The Fullscreen button"): a small button in wide Classic 2D layouts, where the three buttons of the top bar stand 8 pixels further left to make room
    /// for it. It exists in every wide picture (the classic 640 x 480 picture stays exactly as it was). `set_fullscreen_state` tells it whether the game is
    /// full screen now (its picture is then the one that leaves); a click calls the function that set_on_fullscreen gave.
    const UIButton& fullscreen_button() const noexcept { return fullscreen_button_; }
    void set_fullscreen_state(bool on) noexcept { fullscreen_on_ = on; }
    bool fullscreen_state() const noexcept { return fullscreen_on_; }
    /// True when the three buttons and the Fullscreen button stand in the moved places (every wide 2D layout)
    bool top_buttons_moved() const noexcept { return !layout_.is_classic(); }
    /// True while a click on the Fullscreen button would act: the button is there and no window or card of the match covers it (the web page asks: ants_probe 75)
    bool fullscreen_button_active() const noexcept;
    /// How many times the Fullscreen button has acted (a press and a release on it): the web page, which does the fullscreen itself, counts them (ants_probe 76)
    uint32_t fullscreen_clicks() const noexcept { return fullscreen_clicks_; }

    // Mouse & Keyboard Input Dispatch
    bool handle_mouse_down(int32_t x, int32_t y, uint8_t button,
                           sim::SimulationEngine& sim, ViewportCamera& camera, uint16_t mod = 0);
    bool handle_mouse_up(int32_t x, int32_t y, uint8_t button,
                         sim::SimulationEngine& sim, ViewportCamera& camera, uint16_t mod = 0);
    bool handle_mouse_motion(int32_t x, int32_t y,
                             sim::SimulationEngine& sim, ViewportCamera& camera);
    /// The keyboard of the original (Ants.exe FUN_0102609a): a dialog takes every key; with chat on the always-active chat box takes printable keys
    /// and Backspace unless Ctrl is held; F1 quick help, F9 - F12 quick messages (fresh presses only, `repeat` = key repeat), Enter sends the text,
    /// Esc deselects; with Ctrl: A select all, H home hill, L hit point digits, N / P next / previous ant, O options, Q quit, S stop. Nothing else.
    bool handle_key_down(int32_t key, sim::SimulationEngine& sim, ViewportCamera& camera, uint16_t mod = 0, bool repeat = false);

    // Cursor Evaluation & Ground Click Indicators
    CursorType evaluate_cursor(int32_t screen_x, int32_t screen_y,
                               const sim::WorldState& world,
                               const sim::Grid& grid,
                               const ViewportCamera& camera) const;
    /// The cursor that the last evaluate_cursor chose (the frame's, or the one of the click that was handled last)
    CursorType current_cursor() const noexcept { return current_cursor_; }
    void set_on_spawn_click_marker(std::function<void(int32_t, int32_t)> cb) { on_spawn_click_marker_ = std::move(cb); }
    void spawn_click_marker(int32_t world_x, int32_t world_y) {
        if (on_spawn_click_marker_) on_spawn_click_marker_(world_x, world_y);
    }

    // 5-way League-of-Legends-style teammate tactical pings
    void set_ping_callback(std::function<void(PingKind, float, float)> cb) { ping_cb_ = std::move(cb); }
    void add_tactical_ping(PingKind kind, uint8_t sender, std::string sender_name, float world_x, float world_y);
    void toggle_quick_ping() noexcept { quick_ping_armed_ = !quick_ping_armed_; }
    bool is_quick_ping_armed() const noexcept { return quick_ping_armed_; }
    bool is_ping_wheel_active() const noexcept { return ping_wheel_.active; }
    void begin_ping_wheel(int32_t sx, int32_t sy, float wx, float wy, bool from_minimap);
    void update_ping_wheel(int32_t sx, int32_t sy);
    void finish_ping_wheel();
    void cancel_ping_wheel() noexcept;
    const std::vector<TacticalPing>& tactical_pings() const noexcept { return tactical_pings_; }
    const PingWheelState& ping_wheel() const noexcept { return ping_wheel_; }

    // Minimap under-attack alert tracking & Spacebar jump-to-alert (Issue #239)
    void reset_attack_alerts() noexcept {
        attack_alerts_.reset();
    }
    void set_attack_alert_clock_ms(uint64_t now_ms) noexcept {
        attack_alert_clock_external_ = true;
        attack_alert_clock_ms_ = now_ms;
        attack_alerts_.prune(now_ms);
    }
    uint64_t attack_alert_clock_ms() const noexcept { return attack_alert_clock_ms_; }
    bool observe_attack_alerts(const sim::WorldState& world, uint32_t tick, uint64_t now_ms) {
        attack_alert_clock_external_ = true;
        attack_alert_clock_ms_ = now_ms;
        return attack_alerts_.on_tick(world, tick, now_ms, local_player_id_);
    }
    template <typename IsVisibleFn>
    bool observe_attack_alerts(const sim::WorldState& world, uint32_t tick, uint64_t now_ms,
                               IsVisibleFn&& is_clearly_visible) {
        attack_alert_clock_external_ = true;
        attack_alert_clock_ms_ = now_ms;
        return attack_alerts_.on_tick(world, tick, now_ms, local_player_id_,
                                      std::forward<IsVisibleFn>(is_clearly_visible));
    }
    bool record_attack_alert(int32_t world_x, int32_t world_y, uint8_t team_id, bool is_ally,
                             AttackAlertKind kind = AttackAlertKind::UnitDamaged) noexcept {
        return attack_alerts_.record_alert(world_x, world_y, team_id, is_ally, kind, attack_alert_clock_ms_);
    }
    bool jump_to_attack_alert(ViewportCamera& camera, const sim::WorldState& world) noexcept;
    const AttackAlertTracker& attack_alerts() const noexcept { return attack_alerts_; }

    // Chat System & Text Input: the chat box is always active while the option "Participate In Chat" is on (there is no focus)
    const std::string& get_chat_input() const noexcept { return chat_input_; }
    void set_chat_input(const std::string& input) {
        chat_input_ = input;
        if (modern_3d_hud_ && !chat_input_.empty()) hud_3d_.note_chat_activity(clock_ms());
    }
    void handle_text_input(const std::string& text);
    /// The chat box as a finger sees it (the log and the input box, 143 px wide) in the picture's pixels: what a tap on a phone opens the keyboard for (Application::web_chat_box)
    LayoutRect chat_box_rect() const noexcept {
        if (modern_3d_hud_) return hud_3d_.chat_interactive_rect();
        const LayoutRect view = layout_.chat_view();
        return LayoutRect{layout_.right(479), view.y, 143, layout_.bottom(437) - view.y};
    }
    /// A player may write: the option "Participate In Chat" is on and the screen is a match that is played. A recording and a live match that is watched have a chat to read, and no input box, no Send to
    /// buttons, no quick chat keys and no text (view_only(): the watcher is not a player, and what it typed would stand in the log under the name of the first color)
    bool chat_writable() const noexcept { return options_.chat && !view_only_; }
    /// The input box takes text now: the player may write and no dialog is open (in 3D mode, also requires chat input toggled open)
    bool chat_takes_text() const noexcept {
        return chat_writable() && (!is_modal_open() || countdown_takes_chat()) && (!modern_3d_hud_ || hud_3d_.chat_input_open());
    }
    /// True when the player can open or type into chat right now (in 3D mode, true even while collapsed to the corner chip).
    bool chat_can_open() const noexcept {
        return chat_writable() && (!is_modal_open() || countdown_takes_chat());
    }
    /// Programmatically opens the 3D chat input bar immediately (used by 1-tap mobile chat triggers).
    void open_chat_input_now(bool force_all = false) noexcept {
        if (!chat_can_open()) return;
        if (modern_3d_hud_) {
            hud_3d_.open_chat_input(clock_ms(), force_all, is_on_team_);
            chat_focus_ms_ = clock_ms();
            sync_hud_3d_layout();
        }
    }
    /// Programmatically closes the 3D chat input bar (used when a mobile keyboard dismisses without sending).
    void close_chat_input_now() noexcept {
        if (modern_3d_hud_ && hud_3d_.chat_input_open()) {
            hud_3d_.close_chat_input(clock_ms());
            sync_hud_3d_layout();
        }
    }
    /// Updates touch / virtual-gamepad HUD hints (drops "[Enter]" on touch; hides corner chat chip under virtual pad).
    void set_touch_ui(bool touch_on, bool vpad_on) noexcept {
        const bool changed = (hud_3d_.touch_ui() != touch_on) || (hud_3d_.virtual_pad() != vpad_on);
        hud_3d_.set_touch_ui(touch_on, vpad_on);
        if (changed && modern_3d_hud_) sync_hud_3d_layout();
    }
    /// Enter (FUN_010103eb with hasAlly): in 2D Classic sends the text to the team when allied else all;
    /// in 3D Modern HUD toggles chat input open/closed (Shift+Enter forces All channel; Enter on empty closes).
    void send_chat_message(bool shift = false) {
        if (modern_3d_hud_) {
            if (!chat_writable()) return;
            if (!hud_3d_.chat_input_open()) {
                hud_3d_.open_chat_input(clock_ms(), shift, is_on_team_);
                chat_focus_ms_ = clock_ms();
                sync_hud_3d_layout();
                return;
            }
            if (!chat_input_.empty()) {
                const bool to_team = shift ? false : hud_3d_.chat_target_team(is_on_team_);
                send_chat(to_team);
            }
            hud_3d_.close_chat_input(clock_ms());
            sync_hud_3d_layout();
            return;
        }
        send_chat(is_on_team_);
    }
    /// The [All] / [Team] buttons and Enter: sends the text of the chat box (FUN_010103eb) and clears it; nothing when it is empty or chat is off.
    void send_chat(bool to_team);
    /// A network match: called with the text and the team flag of every message the player sends (the entry is also added to the own log at once)
    void set_on_chat_send(std::function<void(const std::string&, bool)> fn) { on_chat_send_ = std::move(fn); }
    /// AddLine (Ants.exe 0x10120e9): an entry is a header ("Name:" or "Name (To Teammate):", in the color of the sender's team, `color_index` 0 black, 1 blue,
    /// 2 red, 3 green; -1 = the local player's; a 138 px label that does not wrap) and a body of at most 100 characters (a 126 px label that wraps by pixels, 10 px
    /// right of the header, color (7, 11, 15)). The entries are stacked with one pixel between them and the log follows the newest (docs 5.56).
    void add_chat_entry(const std::string& sender, const std::string& message, bool team_only = false, int color_index = -1);
    /// AddNewsFlash (0x100e9bb): the header "[m:ss] News Flash:" in color (79, 0, 143) and the text as body.
    void add_news_flash(uint32_t elapsed_ms, const std::string& text);
    /// A chat message that arrives from another player (0x102411a): dropped when the option "Participate In Chat" is off; a team
    /// message is shown only to its sender and to the players whose ally the sender is.
    void receive_chat_message(uint8_t sender, const std::string& name, const std::string& text, bool to_team, const sim::WorldState& world);
    void trigger_quick_chat(size_t index);
    /// The display lines of the chat log (an entry's header line, then its body lines); the color of a line is in get_chat_line_color.
    const std::deque<std::string>& get_chat_log() const noexcept { return chat_log_; }
    /// Color index of a display line: 0..3 header of that team color, 4 news flash header, 5 body text.
    uint8_t get_chat_line_color(size_t line) const noexcept { return line < chat_line_color_.size() ? chat_line_color_[line] : uint8_t{5}; }
    static constexpr size_t kChatInputMax = 100;         // the input box holds 100 characters (0x100dd85)

    /// The text is measured with this renderer (the original measures a label with GDI when it is made); without one every character is 6 px wide. The entries are laid
    /// out again when it changes. The pointer is not owned and must outlive its use.
    void set_text_metrics(const IRenderer* metrics);

    // The chat log window (object [W + 0x4acc], docs 5.56). The view is (482, 299) - (620, 400) = 138 x 101 px; an entry's header is at the view's left edge and its body
    // 10 px to the right; entry k starts one pixel below entry k - 1.
    static constexpr int32_t kChatViewX = ScreenLayout::kChatViewX, kChatViewY = ScreenLayout::kChatViewY, kChatViewW = ScreenLayout::kChatViewW, kChatViewH = ScreenLayout::kChatViewH;
    static constexpr int32_t kChatBodyX = 10, kChatBodyW = 126;
    static constexpr uint32_t kChatFollowPeriodMs = 50;   // CHATAPPD (0x1025282): the follow step of 5 px
    static constexpr int32_t kChatFollowStep = 5;
    static constexpr uint32_t kChatScrollPeriodMs = 100;  // CHATSCRL (0x1025234): 15 px while the pointer is held outside the view
    static constexpr int32_t kChatScrollStep = 15;
    /// The height of the whole log plus one (the `+0x2c` of the window)
    int32_t chat_content_end() const noexcept { return chat_content_end_; }
    /// The top of the window into the log that follows the newest entry (`+0x24`) and the one it moves to (`+0x28`)
    int32_t chat_follow_pos() const noexcept { return chat_follow_pos_; }
    int32_t chat_follow_target() const noexcept { return chat_follow_target_; }
    /// True while the left button drags the log; then the log shows `chat_drag_offset()` instead of `chat_follow_pos()`
    bool chat_dragging() const noexcept { return chat_dragging_; }
    int32_t chat_drag_offset() const noexcept { return chat_drag_offset_; }
    /// The top of the log as it is drawn now
    int32_t chat_view_offset() const noexcept { return chat_dragging_ ? chat_drag_offset_ : chat_follow_pos_; }
    bool in_chat_view(int32_t x, int32_t y) const noexcept {
        return modern_3d_hud_ ? (hud_3d_.chat_panel_active() && hud_3d_.layout().chat_feed.contains(x, y)) : layout_.chat_view().contains(x, y);
    }
    /// The transcript the original writes to chat.txt when the program ends: "date @ time", a blank line, then "header body" per entry
    std::string chat_transcript(const std::string& date_time) const;
    /// Match chat display filter (Settings -> Interface -> Match chat): All chat or Team only. News Flashes always stay visible; stored history is preserved.
    void set_chat_filter(game_menu::ChatFilter filter);
    game_menu::ChatFilter chat_filter() const noexcept { return chat_filter_; }
    /// Active customizable keyboard hotkey map (null falls back to factory defaults).
    void set_hotkeys(const HotkeyMap* hotkeys) noexcept { hotkeys_ = hotkeys; }
    const HotkeyMap& active_hotkeys() const noexcept { return hotkeys_ != nullptr ? *hotkeys_ : HotkeyMap::defaults(); }

    // Team state: the [Team] button and the team destination of Enter exist while the local player has an ally
    bool is_on_team() const noexcept { return is_on_team_; }
    void set_on_team(bool on_team) noexcept { is_on_team_ = on_team; }
    void set_player_name(std::string name) { player_name_ = std::move(name); }
    /// The names of the four teams (the labels of the other players' scores); an empty name shows the color word. The roster says which teams exist.
    void set_team_names(const std::array<std::string, 4>& names) { team_names_ = names; }
    void set_roster_mask(uint8_t mask) noexcept {
        roster_mask_ = static_cast<uint8_t>(mask & 0x0Fu);
        if (modern_3d_hud_) sync_hud_3d_layout();
    }
    /// The rules of the match (the application sets it from the simulation before the screen is built): the start news says "Most kills wins." in 187 instead of "Go get that food!"
    void set_game_mode(sim::GameMode mode) noexcept { game_mode_ = mode; }
    sim::GameMode game_mode() const noexcept { return game_mode_; }
    const std::array<std::string, 4>& team_names() const noexcept { return team_names_; }
    uint8_t roster_mask() const noexcept { return roster_mask_; }
    const std::string& get_player_name() const noexcept { return player_name_; }

    // Selection controls
    void select_ant(uint32_t ant_id, bool is_multi = false);
    void select_base(int32_t team_id) noexcept;
    void clear_selection() noexcept;
    uint32_t get_selected_ant_id() const noexcept { return selected_ant_id_; }
    const std::vector<uint32_t>& get_selected_ant_ids() const noexcept { return selected_ant_ids_; }
    void set_selected_ant_ids(std::vector<uint32_t> ids) {
        selected_ant_ids_ = std::move(ids);
        if (!selected_ant_ids_.empty()) selected_ant_id_ = selected_ant_ids_[0];
        else selected_ant_id_ = 0;
        is_multi_select_mode_ = (selected_ant_ids_.size() > 1);
        sync_hud_3d_layout();
    }
    int32_t get_selected_base_team_id() const noexcept { return selected_base_team_id_; }
    bool is_ant_selected(uint32_t id) const noexcept;
    void select_all_friendly(const sim::WorldState& world);
    uint32_t touch_select_ant(const sim::SimulationEngine& sim, const ViewportCamera& camera,
                              int32_t x, int32_t y, uint32_t previous);
    void select_ants_in_rect(int32_t x1, int32_t y1, int32_t x2, int32_t y2, const sim::WorldState& world, bool additive = false);
    bool is_multi_select() const noexcept { return is_multi_select_mode_ || selected_ant_ids_.size() > 1; }

    // Input task (Ants.exe INPUT, every 50 ms): edge scrolling with the pointer and the minimap drag; see edge_scroll.hpp. `map_w` / `map_h`
    // are the map's size in tiles. Returns true when the view moved. Nothing happens while a dialog is open or the left button is captured.
    bool input_tick(ViewportCamera& camera, uint32_t map_w, uint32_t map_h, int32_t mouse_x, int32_t mouse_y);
    /// Continuous per-frame smooth edge scrolling and minimap panning for 3D mode (integrates dt at the same scroll rate as 50 ms classic ticks).
    bool input_tick_smooth(ViewportCamera& camera, uint32_t map_w, uint32_t map_h, int32_t mouse_x, int32_t mouse_y, float dt);
    /// The countdown card is the only dialog that is up (protocol 21): the chat is open behind it
    bool countdown_takes_chat() const noexcept {
        return show_match_start_modal_ && match_countdown_ && !show_quit_dialog_ && !show_quick_help_ && alliance_dialog_ == AllianceDialog::None;
    }
    /// While the card is the only dialog that is up the player may LOOK AROUND: the edge strips, the minimap, a drag on the map, the wheel and two fingers move and zoom the view, and nothing of the
    /// match can be picked or ordered (docs/VIEW_AND_HUD.md, "The countdown card")
    bool countdown_takes_camera() const noexcept { return countdown_takes_chat(); }
    /// A dialog (options, quit, quick help, the "get ready" modal) is open: it gets all input, the hover and scroll logic does not run.
    bool is_modal_open() const noexcept {
        return show_quit_dialog_ || show_quick_help_ || show_match_start_modal_ || alliance_dialog_ != AllianceDialog::None;
    }
    /// The left button is captured by the map (a rubber band), the minimap or a button (`[5534]` != 0): no edge scrolling then.
    bool is_input_captured() const noexcept;
    /// The step of the edge scroll at a pointer position (edge_scroll.hpp), in SCREEN pixels, for the camera's zoom: the same distance on the screen at every zoom (the camera moves by
    /// step / zoom world pixels). `rate` is the scroll setting 0 .. 99; the map is map_tiles_w x map_tiles_h tiles. At the zoom 1 it is edge_scroll_step with the camera's world origin.
    EdgeScroll edge_step(const ViewportCamera& camera, int32_t x, int32_t y, int32_t rate, int32_t map_tiles_w, int32_t map_tiles_h,
                         int32_t inner_width = detail::kInnerWidth) const noexcept;
    /// May the wheel or the middle button change the zoom of the view now? Not while a dialog or a page is open (options, quick help, quit, alliance, "get ready"), not while a press holds
    /// the mouse (a rubber band, the minimap, a button, the right button, the chat log's drag): a zoom in the middle of a drag would move the world under it. The position is the
    /// caller's (over_map: the pointer must be over the map view, not over a panel).
    bool view_zoom_allowed() const noexcept { return (!is_modal_open() || countdown_takes_camera()) && !is_input_captured() && !chat_dragging_; }
    /// May a touch screen's two fingers move and zoom the view now? As view_zoom_allowed, except that the press that the first finger holds on the map view itself (a rubber band, the right
    /// button's press there) is no reason to refuse: the gesture ends it (cancel_press). Any other press (a button, the minimap, the chat log) still is.
    bool view_gesture_allowed() const noexcept {
        return (!is_modal_open() || countdown_takes_camera()) && !chat_dragging_ && !is_radar_dragging_ && right_capture_ != 2 && !help_button_.is_pressed && !options_button_.is_pressed && !quit_button_.is_pressed && !fullscreen_button_.is_pressed &&
               !send_to_button_.is_pressed && !team_button_.is_pressed && !(modern_3d_hud_ && hud_3d_.replay_dock().is_captured());
    }
    /// A replay is for looking: the picture is not a place to click. With this on nothing can be picked (no click, no drag box, no corner marks, no Move and Stop buttons, no order markers, no
    /// ant voice, no Ctrl+A / H / N / P, no inspect panel) and the pointer over the map is the plain arrow; the minimap, the edge scroll, the zoom and the buttons work as ever. Only a replay
    /// sets it (Application::start_replay): a match that is played is the same.
    void set_view_only(bool on) noexcept { view_only_ = on; view_only_pressed_ = false; }
    bool view_only() const noexcept { return view_only_; }
    /// Disables screen-edge scrolling and edge-scroll cursor arrows (e.g. while Auto-Follow or Camera Lock is active in replay/spectate).
    void set_edge_scroll_disabled(bool on) noexcept { edge_scroll_disabled_ = on; }
    bool edge_scroll_disabled() const noexcept { return edge_scroll_disabled_; }
    /// Prevents minimap clicks/drags from panning the camera (while hands-free Camera Lock is active in replay/spectate).
    void set_minimap_pan_locked(bool on) noexcept {
        minimap_pan_locked_ = on;
        if (on) is_radar_dragging_ = false;
    }
    bool minimap_pan_locked() const noexcept { return minimap_pan_locked_; }
    bool is_radar_dragging() const noexcept { return is_radar_dragging_; }
    /// The ring on the minimap that shows where the busiest place is now (the camera of a replay, docs/REPLAYS.md "The camera"; not always the place that the camera is locked on): solid when the camera is Auto, dashed when it is only a hint
    void set_camera_ring(bool shown, int32_t world_x, int32_t world_y, bool solid) noexcept {
        ring_shown_ = shown;
        ring_x_ = world_x;
        ring_y_ = world_y;
        ring_solid_ = solid;
    }
    bool is_dragging() const noexcept { return is_dragging_; }
    bool camera_ring_shown() const noexcept { return ring_shown_; }
    bool camera_ring_solid() const noexcept { return ring_solid_; }
    /// Every press that is in progress ends with no act: the rubber band (no selection), the minimap's and the right button's press (no order), the chat log's drag and the pressed buttons
    /// (nothing fires). For a touch that the browser took away, or that a second finger turned into a gesture. The dialogs' and pages' buttons end as a release away from them.
    void cancel_press() noexcept;

    // Status line (Ants.exe PostStatus): one slot, 5 s life, flash flag; see status_line.hpp
    void post_status(const std::string& text, bool flash = false) { status_is_selection_ = false; status_line_.post(text, flash); }
    /// Posts the original's text of a string id (flash flag from the table); `arg` fills its `%s`.
    void post_status_id(uint16_t string_id, const std::string& arg = {});
    void clear_status() { status_is_selection_ = false; status_line_.clear(); }
    const StatusLine& status_line() const noexcept { return status_line_; }

    // Pointer model (Ants.exe FUN_0102737e / FUN_01027530 / FUN_010277f4 / FUN_01027b51 / FUN_01026aa3): the cursor mode decides what a
    // click does. Panel mode [54ec]: 1 nothing selected, 2 a hill, 3 one own ant, 4 several own ants, 5 another player's ant (inspect).
    enum class PanelMode : uint8_t { None = 1, Base = 2, OneAnt = 3, Ants = 4, Other = 5 };
    PanelMode panel_mode(const sim::WorldState& world) const;
    /// FUN_010282e0: true and the type when all selected own ants have the same type (the ability pedestal and the panel text ask it with flag 0: what the ant IS, FUN_0100f9cb(ant, 0)).
    /// `for_orders` is the flag 1 of the cursor (FUN_01026f91, 0x1026f9d) and of the right click (0x1027da6, 0x1027db3): the getter's own-type branch for Bomber, Fire and Swimmer
    /// (0x100f9eb - 0x100fa27) answers Worker for such an ant while its action is anything but idle, walking or stunned (0, 1, 3), so a busy bomber is no bomber for the special target
    /// and the right click; every other ant (a thief, a combat ant, a worker of any default type) answers as with flag 0.
    bool homogeneous_type(const sim::WorldState& world, sim::AntType& type, bool for_orders = false) const;
    /// The simulation that answers the cursor's special-target question (FUN_01026f91); without it no tile is a special target.
    void set_sim_query(const sim::SimulationEngine* sim) noexcept { sim_query_ = sim; }
    const sim::SimulationEngine* sim_query() const noexcept { return sim_query_; }

    // Override the simulation anchor with the last drawn water position, in world pixels.
    using SwimmerAnchor = std::function<void(uint32_t, int32_t&, int32_t&)>;
    void set_swimmer_anchor(SwimmerAnchor fn) { swimmer_anchor_ = std::move(fn); }
    /// The world that the picture shows, when it is not the engine's own (ants_app/others_view.hpp: the other players' ants are the confirmed engine's): what the pointer, the cursor, the selection
    /// and the keys look at, as the picture does. Null (the default, and whenever the picture is the shown engine's): the engine's own world. An order is always run against the engine's own world: it
    /// is the engine that the command meets. The application sets it before every call that takes the engine; it never outlives the world it points to (it is set again or cleared at every one)
    void set_shown_world(const sim::WorldState* world) noexcept { shown_world_ = world; }
    /// Where an attack order on a picked ant aims: the picked ant (as drawn) and the tile that the order names; false leaves the tile where the ant is drawn. Empty: the picked ant's own tile
    using AimTile = std::function<bool(const sim::AntSnapshot& picked, sim::TileCoord& tile)>;
    void set_aim_tile(AimTile fn) { aim_tile_ = std::move(fn); }
    /// Where the HUD sends the player's commands (group orders, Stop, hatch, alliance offers): a single-player game applies them at once (null =
    /// the engine itself), a network match hands them to the turn manager, which applies them at the agreed turn.
    void set_command_sink(sim::CommandSink* sink) noexcept { command_sink_ = sink; }

    /// The two command pedestals are latched visually (slot modes [54f8] / [54fc] = 2): the move pedestal only suppresses the rubber band,
    /// the ability pedestal makes valid targets show the target cursor; an accepted order, the other pedestal, Stop or a deselect release them.
    bool is_move_latched() const noexcept { return slot_latched_[0]; }
    bool is_ability_latched() const noexcept { return slot_latched_[1]; }
    /// BTNPUSH (FUN_01028ffe): the pedestal of slot 0 / 1 / 2 (move-hatch-ally / ability / stop) shows pressed for 125 ms after an order
    bool is_pedestal_flashing(int slot) const noexcept {
        if (slot < 0 || slot > 2) return false;
        const uint32_t now = ticks_fn_ ? ticks_fn_() : ants::app::sdl::ticks_ms();
        return now < btnpush_until_ms_[slot];
    }
    void unlatch_pedestals() noexcept { slot_latched_[0] = false; slot_latched_[1] = false; }

    /// The most commands that one click or Stop sends: a move, a group attack or a Stop of more than sim::kMaxCommandAnts ants goes out as several commands in one go. The sequencer takes
    /// 64 commands from a player in a turn (net::Sequencer::Config::max_commands_per_turn), shared with the player's other commands of that turn; a click stays well below it. Ants beyond
    /// kMaxAntsPerClick are not ordered (for a move or an attack the selection is sorted nearest the clicked tile first before the budget cuts it, so those are the farthest), and the status line says so. A special order (steal, bomb, fire, bridge) is never chunked: one command, as the original gives it.
    static constexpr size_t kMaxCommandsPerClick = 48;
    static constexpr size_t kMaxAntsPerClick = kMaxCommandsPerClick * sim::kMaxCommandAnts;
    /// The group order of the original (FUN_010287b5) for the selected own ants: `special` and `attack` are its two flags. Returns the ant that
    /// acknowledged (0 = none).
    uint32_t order_selected(sim::SimulationEngine& sim, sim::TileCoord tile, bool special, bool attack);
    /// A left click at the release point (FUN_010277f4): the cursor mode there decides.
    void pointer_click(sim::SimulationEngine& sim, ViewportCamera& camera, int32_t x, int32_t y, bool shift);
    /// A right release (FUN_01027b51): `capture` is what the press captured (0 nothing, 1 the map view, 2 the minimap); the order goes to the
    /// tile of the press point, the cursor mode is the one of the release point.
    void pointer_right_click(sim::SimulationEngine& sim, ViewportCamera& camera, int capture, int32_t press_x, int32_t press_y, int32_t x, int32_t y, bool shift);
    /// A left release (FUN_01027530): a rubber band of at most 4 px in both directions is a click at the release point, a bigger one selects.
    void pointer_release(sim::SimulationEngine& sim, ViewportCamera& camera, int32_t x, int32_t y, bool shift);
    /// The stop order of the selected own ants (FUN_01028a60) with its status text.
    void stop_selected(sim::SimulationEngine& sim);
    /// Group special commands (Issue #79): multi-Thief simultaneous raid and cooperative Fire Ant / Bomber tile painting & queueing.
    bool is_special_painting() const noexcept { return special_paint_.active(); }
    const GroupSpecialPaintState& special_paint() const noexcept { return special_paint_; }
    bool has_active_special_queue() const noexcept { return !special_queue_.empty(); }
    const GroupSpecialQueue& special_queue() const noexcept { return special_queue_; }
    size_t tick_special_queue(sim::SimulationEngine& sim);
    uint32_t issue_multi_thief_raid(sim::SimulationEngine& sim, sim::TileCoord tile);
    GroupSpecialDispatchResult commit_group_special_tiles(sim::SimulationEngine& sim,
                                                          const std::vector<sim::TileCoord>& tiles,
                                                          bool append);
    /// Convenience used by the tests and the pointer code: a plain group move order to a tile (special 0, attack 0).
    void dispatch_move_order(int32_t target_tile_x, int32_t target_tile_y, sim::SimulationEngine& sim);
    /// A group attack order at the tile of the given ant.
    void dispatch_attack_order(uint32_t target_enemy_id, sim::SimulationEngine& sim);
    /// The ant under a click at a world position (Ants.exe FUN_01026904 with FUN_01026a39): the 3x3 tiles around the clicked
    /// tile are scanned (rows outer, columns inner) and an ant registered on one of them is hit when the click lies in the
    /// half-open rectangle around its sprite position (combat ant [x-24, x+24) x [y-38, y+16), every other type
    /// [x-20, x+20) x [y-32, y+16)); overlaps tie-break by squared distance to the hitbox center (px, (top + bottom) / 2).
    /// There is no filter: dying, flying, drowning, scuffling and underground ants are hit as well, and tactical fog hides
    /// undrawn ants.
    const sim::AntSnapshot* pick_ant_at(const sim::WorldState& world, int32_t world_x, int32_t world_y) const;


    // Pedestal Action Buttons
    const UIButton& get_move_pedestal_button() const noexcept { return move_pedestal_button_; }
    const UIButton& get_ability_pedestal_button() const noexcept { return ability_pedestal_button_; }

    // Dialog and Modal overlays
    void open_quit_dialog() noexcept {
        release_capture();
        show_quit_dialog_ = true;
    }
    void close_quit_dialog() noexcept { show_quit_dialog_ = false; }
    bool is_quit_dialog_open() const noexcept { return show_quit_dialog_; }
    /// The quit dialog alone, where render() draws it (nothing when it is not open): the catch-up screen of a way back has no match under it, and its Esc still asks
    void render_quit_dialog_alone(IRenderer& renderer, const assets::AssetArchive& assets);
    void set_on_quit(std::function<void()> cb) { on_quit_ = std::move(cb); }
    /// Esc with nothing to cancel (nothing selected, no pedestal latched; a first press, not a held key): the settings menu is asked for (application_game_menu.cpp)
    void set_on_menu_request(std::function<void()> cb) { on_menu_request_ = std::move(cb); }
    /// What the settings menu does to one of the original's options: the value is taken, stored and applied (the same state that the sound, the chat and the edge scroll read)
    void set_option(OptionSetting setting, int32_t value, bool save = true);
    /// A quick chat text (index 0 .. 3: F9 .. F12) from the settings menu: printable ASCII, at most 100 characters, kept and written to the profile
    void set_quick_chat(size_t index, const std::string& text);
    /// The settings menu is drawn over the match (the desktop's panel): the Options button stays down while it is up
    void set_menu_latched(bool on) noexcept {
        menu_latched_ = on;
        if (on) hud_3d_.clear_hover();
    }
    /// Clears transient 3D HUD hover state (e.g. when the pointer leaves the window or loses focus).
    void clear_hover() noexcept { hud_3d_.clear_hover(); }
    /// A drag or a held button that began before the settings menu opened is let go without its act
    void release_input() noexcept { cancel_press(); }
    bool has_selection() const noexcept { return selected_ant_id_ != 0 || !selected_ant_ids_.empty() || selected_base_team_id_ >= 0; }

    /// The quick help (F1, the Help button; Ants.exe FUN_010145d2): it closes only by its Return button (the button class: captured at the press, acts at the release)
    /// or by the keys Enter, Esc, C and X (either case); a click anywhere else does nothing. (`M` would open the More Help dialog: not built, docs 5.52.)
    void open_quick_help() noexcept { release_capture(); quick_help_return_.reset(); show_quick_help_ = true; }
    void close_quick_help() noexcept { show_quick_help_ = false; quick_help_return_.reset(); }
    bool is_quick_help_open() const noexcept { return show_quick_help_; }
    const ScreenButton& quick_help_return_button() const noexcept { return quick_help_return_; }

    /// The original's options that the game keeps (the settings menu changes them: sound and music volume, scroll speed, chat, quick help at startup, the four quick chat texts). A setting that is
    /// changed is written to the config store (when there is one) and applied at once: the Sound Volume calls `set_on_sfx_volume` and plays the test voice, the Music Volume calls
    /// `set_on_music_volume`, the Scroll Speed is read by the input tick, the chat switch by the chat box.
    OptionsState& options() noexcept { return options_; }
    const OptionsState& options() const noexcept { return options_; }
    /// Where the profile is written (null: nowhere); the program's start loads `options()` from the same store
    void set_config_store(ConfigStore* store) noexcept { config_store_ = store; }

    /// The Sound Volume and Music Volume sliders' callbacks get the value 0 .. 100 (the integer of the original's profile)
    void set_on_sfx_volume(std::function<void(int32_t)> cb) { on_sfx_volume_ = std::move(cb); }
    void set_on_music_volume(std::function<void(int32_t)> cb) { on_music_volume_ = std::move(cb); }
    void set_on_play_sfx(std::function<void(uint32_t)> cb) { on_play_sfx_ = std::move(cb); }
    void play_sfx(uint32_t sound_id) { if (on_play_sfx_) on_play_sfx_(sound_id); }

    int32_t get_sound_volume() const noexcept { return options_.sound_volume; }
    int32_t get_music_volume() const noexcept { return options_.music_volume; }
    /// The Scroll Speed 0 .. 99 that the edge scroll uses (its half extent is this + 10)
    int32_t get_scroll_speed() const noexcept { return options_.scroll_speed; }
    bool is_chat_enabled() const noexcept { return options_.chat; }
    bool is_quick_help_enabled() const noexcept { return options_.quick_help; }
    const std::string& get_quick_chat_key(size_t index) const {
        static const std::string empty;
        return (index < 4) ? options_.quick_chat[index] : empty;
    }

    /// Ctrl+L (0x1026440): the original prints the hit points of every ant as text. Here it flips the ant health marks (health_marks.hpp: a bar over the ants, or a number at the lower right of each) between Off and the
    /// mode they had before. A tweak of the original: marks on hurt ants are the default (the original starts with the numbers off).
    health::Setting ant_health() const noexcept { return health_; }
    void set_ant_health(health::Setting setting) noexcept {
        health_ = setting;
        if (setting.when != health::When::Off) health_resume_ = setting.when;
    }

    /// The alliance dialogs (Ants.exe FUN_01015b65 invitation, FUN_010160e2 waiting, FUN_01016438 confirmation; docs 5.42). They follow from the state of the
    /// simulation, never from an event: the invitee sees the question while an offer to it is pending (Accept / Decline; keys A, D, Esc), the proposer sees the
    /// waiting dialog while its offer is pending (Withdraw; keys W, Esc), and a team that is about to be broken (a new offer while allied, an attack on the
    /// ally) asks first (Yes / No; keys Y, N, Esc). Only one dialog is open at a time and none opens while another dialog is.
    enum class AllianceDialog : uint8_t { None, Invitation, Waiting, BreakConfirm };
    AllianceDialog alliance_dialog() const noexcept { return alliance_dialog_; }
    /// The other team of the open dialog: the proposer (Invitation), the invitee (Waiting), the ally that would be left (BreakConfirm)
    uint8_t alliance_dialog_team() const noexcept { return alliance_other_; }
    const std::string& alliance_dialog_text() const noexcept { return alliance_text_; }
    /// The ally pedestal's click (FUN_0100c7ac): without an ally the offer goes out at once, with one the confirmation comes first
    void request_team_up(sim::SimulationEngine& sim, uint8_t target);

    /// The "Get ready to play!" dialog that every match opens with (Ants.exe 0x1017127: the original's picture, text and footer, and it takes every click and key while it is up). Its clock is
    /// the HUD's own: update() counts it in steps of 50 ms. The application calls update() for every simulation tick AND for every 50 ms of real time while the dialog is up, because the simulation
    /// does not run while it is (the remake's deliberate deviation from the original, which runs the match clock behind the dialog: sim::kMatchStartDialogMs). A local game's dialog (the default)
    /// closes itself after kMatchStartDialogMs of those steps; the dialog of a match of the network (`until_dismissed`) stays until dismiss_match_start_modal(), which the application calls when
    /// the match's first turn has executed (the host seals it kMatchStartDelayMs after the match began). No click or key closes it.
    bool is_match_start_modal_active() const noexcept { return show_match_start_modal_; }
    void start_match_modal(bool until_dismissed = false) noexcept {
        release_capture();
        show_match_start_modal_ = true;
        match_start_modal_ticks_ = 0;
        match_start_modal_until_dismissed_ = until_dismissed;
    }
    /// The 50 ms steps that the dialog has been up (update() counts them; 0 once it was opened)
    uint32_t match_start_modal_ticks() const noexcept { return match_start_modal_ticks_; }
    void dismiss_match_start_modal() noexcept {
        show_match_start_modal_ = false;
        match_countdown_ = false;
        if (look_dragging_) {                                // a drag on the map that the first turn finds still held: its release is nobody's (it must not click in the match)
            look_dragging_ = false;
            swallow_release_ = true;
        }
    }
    /// Protocol 21: the dialog of a match of a room with two or more people is a COUNTDOWN CARD (countdown_card.hpp): the count of the seconds that the host still holds the first turn, the colors with who
    /// plays them, and a Fullscreen button, in the middle of the map view. The dialog is up as ever (until dismiss_match_start_modal: the match's first turn), and every click and key stays out of the match, but
    /// the chat is the player's now: typing, Enter, F9 - F12, the All and Team buttons, and the Quit button (Ctrl+Q) work, because the people in the room are there to talk. `ms_left` is what the application
    /// reckons from its clock; it calls set_match_countdown_left_ms every frame.
    void start_match_countdown(int64_t ms_left, const std::array<CountdownSeat, 4>& seats) {
        start_match_modal(true);
        match_countdown_ = true;
        match_countdown_left_ms_ = ms_left;
        countdown_seats_ = seats;
        card_look_ = 0;                                      // (solid until the view moves)
        card_rest_steps_ = UINT32_MAX;
    }
    /// The round trip that the row of `seat` shows now (protocol 31: the person's round trip to the server, -1: none yet)
    void set_countdown_ping(size_t seat, int32_t ping_ms = -1) noexcept {
        if (seat >= countdown_seats_.size()) return;
        countdown_seats_[seat].ping_ms = ping_ms;
    }
    bool is_match_countdown_active() const noexcept { return show_match_start_modal_ && match_countdown_; }
    void set_match_countdown_left_ms(int64_t ms_left) noexcept { match_countdown_left_ms_ = ms_left; }
    int64_t match_countdown_left_ms() const noexcept { return match_countdown_left_ms_; }
    const std::array<CountdownSeat, 4>& countdown_seats() const noexcept { return countdown_seats_; }       // who the card lists (its rows, and so its line)
    /// Where the Fullscreen button is (the picture's pixels): the page's button is laid over this place on the web (ants_probe 61 - 64), the native game draws its own there and calls the function that
    /// set_on_fullscreen gave when it is clicked
    LayoutRect countdown_button_rect() const noexcept { return card_new_look_ ? countdown_card_now().button : classic_countdown_layout(layout_.view()).button; }
    /// For the page's button (ants_probe 67 - 69): the card's bottom edge, the bottom of what lies above the button (the rows, the count, the hint of the classic card) and the card's width, in the picture's pixels
    int32_t countdown_card_bottom() const noexcept { return card_new_look_ ? countdown_card_now().card.bottom() : classic_countdown_layout(layout_.view()).card.bottom(); }
    int32_t countdown_content_bottom() const noexcept {
        if (!card_new_look_) return classic_countdown_layout(layout_.view()).hint_y + 20;                    // (the hint line: 18 px letters)
        const LayoutRect c = countdown_card_now().content;
        return c.bottom();
    }
    int32_t countdown_card_width() const noexcept { return card_new_look_ ? countdown_card_now().card.w : kClassicCardW; }
    void set_on_fullscreen(std::function<void()> fn) { on_fullscreen_ = std::move(fn); }
    /// The card is see-through while the view moves (the camera of the player: the edge scroll, the minimap, a drag, the wheel, two fingers) and solid again a moment after it stops. The application
    /// says when the view moved (note_view_moved, once per frame at most); update() takes it from there in its steps of 50 ms.
    void note_view_moved() noexcept { if (show_match_start_modal_ && match_countdown_) card_rest_steps_ = 0; }
    /// How see-through the card is now, 0 (solid) .. 255 (as see-through as it gets), and how much of itself the wells, the writing and the button keep at that moment (255: all of it; ants_probe 66, which
    /// the page's own Fullscreen button follows)
    int32_t countdown_card_look() const noexcept { return card_look_; }
    int32_t countdown_card_opacity() const noexcept { return 255 - card_look_ * (255 - kCardFrontSeeThrough) / 255; }
    /// Is the view being dragged now (a press on the map that moves the view, during the countdown)
    bool is_looking() const noexcept { return look_dragging_; }
    /// The dialog's length in steps of 50 ms (a local game's dialog closes itself after this many)
    static constexpr uint32_t kMatchStartModalSteps = sim::kMatchStartDialogMs / sim::TICK_MS;
    bool is_shift_held() const noexcept;
    void set_shift_held(bool held) noexcept { shift_held_ = held; }

private:
    void render_match_countdown(IRenderer& renderer, const assets::AssetArchive& assets);
    CountdownCard countdown_card_now() const noexcept;            // the new card at this frame's scale and for the players that it lists
    bool handle_countdown_key(int32_t key, uint16_t mod, bool repeat);
    bool handle_countdown_mouse_down(int32_t x, int32_t y, uint8_t button, sim::SimulationEngine& sim, ViewportCamera& camera);
    bool handle_countdown_mouse_up(int32_t x, int32_t y, bool left_release, bool fire_options, bool fire_quit, bool fire_all, bool fire_team);
    void render_top_bar(IRenderer& renderer, const assets::AssetArchive& assets, const sim::WorldState& world);
    void render_radar(IRenderer& renderer, const assets::AssetArchive& assets, const sim::WorldState& world, const ViewportCamera& camera);
    void render_radar_in_rect(IRenderer& renderer, const assets::AssetArchive& assets, const sim::WorldState& world, const ViewportCamera& camera, const LayoutRect& mini);
    void render_radar_modern_3d(IRenderer& renderer, const sim::WorldState& world, const ViewportCamera& camera, const LayoutRect& mini);
    void render_modern_3d(IRenderer& renderer, const assets::AssetArchive& assets, const sim::WorldState& world, const ViewportCamera& camera);
    void sync_hud_3d_layout() noexcept;
    void sync_hud_3d_world(const sim::WorldState& world) noexcept;
    void render_news_banner(IRenderer& renderer, const assets::AssetArchive& assets, const sim::WorldState& world);
    /// One team's label and score box (Ants.exe FUN_0100dbe2 labels, FUN_01021e36 boxes; docs 5.53): the slot follows the team index (the local team has the top bar's,
    /// the others the three bottom slots in index order, absent teams leave theirs), a team that is absent or has dropped out has its box covered (scorcovr), an allied team's
    /// box is half its color and half its ally's and shows the two scores added
    void render_score_team(IRenderer& renderer, const assets::AssetArchive& assets, const sim::WorldState& world, uint8_t team);
    void render_quit_dialog(IRenderer& renderer, const assets::AssetArchive& assets);
    void render_alliance_dialog(IRenderer& renderer, const assets::AssetArchive& assets);
    void update_alliance_dialog(const sim::WorldState& world);
    void open_alliance_dialog(AllianceDialog kind, uint8_t other, std::string text);
    void close_alliance_dialog() noexcept;
    /// The answer of the open dialog: Accept / Withdraw / Yes (`yes` true) or Decline / No; sends the commands of the original's callbacks
    void answer_alliance_dialog(sim::SimulationEngine& sim, bool yes);
    std::string alliance_name(uint8_t team) const;
    std::string alliance_color_word(uint8_t team) const;
    /// The ally pedestal of another player's hill (FUN_01027f07 mode 2, 0x1028188): more than two live players (FUN_0100c58a counts the teams whose +0x64 is
    /// clear) and the local team has not dropped out itself
    bool ally_pedestal_possible(const sim::WorldState& world) const;
    void render_quick_help(IRenderer& renderer, const assets::AssetArchive& assets);
    void draw_dialog_frame(IRenderer& renderer, const assets::AssetArchive& assets);
    void draw_top_buttons_corner(IRenderer& renderer, const assets::AssetArchive& assets);
    void draw_fullscreen_button(IRenderer& renderer, const assets::AssetArchive& assets);
    void render_match_start_modal(IRenderer& renderer, const assets::AssetArchive& assets);
    void render_marquee_box(IRenderer& renderer);
    void render_hill_orders(IRenderer& renderer, const sim::WorldState& world, const ViewportCamera& camera, const LayoutRect* radar) const;
    void render_special_paint_overlay(IRenderer& renderer, const sim::WorldState& world, const ViewportCamera& camera) const;
    void render_pedestal_glow(IRenderer& renderer, const assets::AssetArchive& assets, int pedestal_idx);
    /// A piece of the panel or the top bar that the original draws as frame 0 of the animation `name` at (dx, dy)
    void draw_ui(IRenderer& renderer, const assets::AssetArchive& assets, const char* name, int32_t dx, int32_t dy);
    /// A button of the top bar (the help, options or quit): in classic 640 x 480 only hover and down are drawn; in wide 2D layouts all three states are drawn 8 px left
    void draw_top_button(IRenderer& renderer, const assets::AssetArchive& assets, const char* up, const char* hover, const char* down, bool is_down, bool is_hovered);
    /// Places every rectangle of the layout (the buttons of the top bar and the panel, the pedestal slots); run by init() and set_layout()
    void apply_layout();
    /// Is the point on pedestal slot 0 (Move / hatch / ally), 1 (ability) or 2 (Stop)? The slots are the three pedestal buttons' rectangles (FUN_01028d30, half-open)
    bool in_slot(int slot, int32_t x, int32_t y) const noexcept;

    ScreenLayout layout_{ScreenLayout::classic()};
    uint8_t local_player_id_{0};
    sim::GameMode game_mode_{sim::GameMode::HighestScore};
    uint32_t selected_ant_id_{0};
    std::vector<uint32_t> selected_ant_ids_{};
    // The original's panel [54ec] is 4 ("several ants"). It is stored by the selection operations and never recounted: a shift add or shift drag sets it
    // even when one ant is selected, which makes the next click a group move (no automatic target cursor, no ability pedestal).
    bool is_multi_select_mode_{false};
    int32_t selected_base_team_id_{-1};
    std::function<void(const std::string&, bool)> on_chat_send_;
    std::function<std::string(const sim::NewsEvent&)> news_note_;
    // The chat log (docs 5.56): the entries with their layout, the display lines that derive from them, and the state of the window
    struct ChatEntry {
        std::string header;                    // "Name:" ...
        std::string body;                      // the message, at most 100 characters
        uint8_t color{5};                     // 0 .. 3 the team colors, 4 a news flash
        bool team_only{false};                 // true for team-only chat ("(To Teammate):")
        bool is_news{false};                   // true for News Flash / system notices (always visible)
        uint32_t posted_ms{0};                // clock_ms() when posted (drives gentle recency fade in 3D HUD)
        int32_t top{0};                        // the top in the log: the bottom of the entry before plus one
        int32_t header_h{0};                   // the header label's height (one line)
        int32_t body_h{0};                     // the body label's height (its wrapped lines)
        std::vector<std::string> body_lines;   // the body wrapped at 126 px
        int32_t bottom() const noexcept { return top + header_h + body_h; }
    };
    game_menu::ChatFilter chat_filter_{game_menu::ChatFilter::All};
    bool chat_entry_visible(const ChatEntry& entry) const noexcept {
        return chat_filter_ == game_menu::ChatFilter::All || entry.team_only || entry.is_news;
    }
    bool has_visible_chat_entries() const noexcept;
    void visible_chat_activity_summary(size_t& out_count, uint32_t& out_newest_ms) const noexcept;
    std::vector<ChatEntry> chat_entries_{};
    std::deque<std::string> chat_log_{};       // the display lines: a header line, then the body lines, of every entry
    std::deque<uint8_t> chat_line_color_{};   // parallel to chat_log_ (see get_chat_line_color)
    const IRenderer* text_metrics_{nullptr};
    int32_t chat_content_end_{0};              // +0x2c
    int32_t chat_follow_pos_{0};               // +0x24
    int32_t chat_follow_target_{0};            // +0x28
    bool chat_follow_task_{false};             // CHATAPPD is scheduled
    uint32_t chat_follow_due_ms_{0};
    bool chat_dragging_{false};                // +0x34
    int32_t chat_drag_offset_{0};              // +0x48
    int32_t chat_drag_x_{0};                   // +0x40, +0x44: the pointer of the last press or drag event
    int32_t chat_drag_y_{0};
    bool chat_scroll_task_{false};             // CHATSCRL is scheduled
    uint32_t chat_scroll_due_ms_{0};
    const sim::SimulationEngine* sim_query_{nullptr};
    SwimmerAnchor swimmer_anchor_;
    const sim::WorldState* shown_world_{nullptr};
    AimTile aim_tile_;
    const sim::WorldState& world_of(const sim::SimulationEngine& sim) const { return shown_world_ != nullptr ? *shown_world_ : sim.get_world_state(); }        // (what the picture shows: the pointer picks from it)
    sim::TileCoord attack_tile(const sim::AntSnapshot& picked) const;       // (the tile that an attack order on the picked ant names)
    sim::CommandSink* command_sink_{nullptr};
    sim::CommandResult submit_command(sim::SimulationEngine& sim, const sim::Command& command) {
        return command_sink_ != nullptr ? command_sink_->submit(command) : sim.apply_command(command);
    }
    bool slot_latched_[2]{false, false};        // pedestal slots 1 and 2 latched
    uint32_t btnpush_until_ms_[3]{0, 0, 0};     // BTNPUSH (FUN_01028ffe): a pedestal shows pressed for 125 ms after an accepted order
    uint32_t input_lock_ticks_{0};              // after Stop (FUN_01028bdd): mouse input is ignored for 250 ms, then the selection is dropped
    bool pending_deselect_{false};
    int32_t right_press_x_{0};
    int32_t right_press_y_{0};
    int right_capture_{0};                      // what the right press captured: 0 nothing, 1 the map view, 2 the minimap
    bool right_press_shift_{false};
    GroupSpecialPaintState special_paint_{};
    GroupSpecialQueue special_queue_{};
    bool slot2_attack_kind_{false};             // the selection's ability pedestal is the attack pedestal (a combat ant), set by order_selected
    void flash_pedestal(int slot) noexcept;
    bool pedestal_press(sim::SimulationEngine& sim, int32_t x, int32_t y);
    /// Accepted-order feedback of FUN_010277f4 / FUN_01027b51: a latched pedestal pops up, otherwise the pedestal of the order flashes
    void order_feedback(bool special, bool attack);
    /// The rubber band (FUN_0102653f) in screen pixels: the bounding box of the press point and the pointer (kept 1 px inside the view), widened
    /// by 1 px on both sides in a direction without extent. The rectangle is half-open, `right` / `bottom` are the largest coordinates.
    struct BandRect { int32_t left, top, right, bottom; };
    BandRect band_rect() const noexcept;
    /// Opening a dialog removes a displayed rubber band and releases the captures
    void release_capture() noexcept { is_dragging_ = false; is_radar_dragging_ = false; look_dragging_ = false; swallow_release_ = false; countdown_button_pressed_ = false; right_capture_ = 0; right_press_shift_ = false; special_paint_.reset(); hud_3d_pointer_captured_ = false; hud_3d_.cancel_press(); cancel_ping_wheel(); end_chat_drag(); }
    /// The cursor's special-target question (FUN_01026f91) for the selected ants' common type
    bool special_target(const sim::SimulationEngine* query, const sim::WorldState& world, sim::TileCoord tile, PanelMode panel) const;
    size_t selected_own_count(const sim::WorldState& world) const;
    sim::GroupSpecialKind infer_visible_special_kind(const sim::SimulationEngine& sim,
                                                     const sim::WorldState& world,
                                                     sim::AntType type,
                                                     const std::vector<sim::TileCoord>& tiles) const;
    std::vector<sim::TileCoord> filter_visible_special_tiles(const sim::SimulationEngine& sim,
                                                             const sim::WorldState& world,
                                                             sim::GroupSpecialKind kind,
                                                             const std::vector<sim::TileCoord>& tiles) const;
    /// Closest attackable enemy ant (non-own, non-ally, not standing on a hill, visible under tactical fog) whose click box contains (world_x, world_y).
    const sim::AntSnapshot* pick_attackable_enemy_at(const sim::WorldState& world, int32_t world_x, int32_t world_y) const;
    /// Picks the ant for cursor/click resolution: when friendly ant(s) are selected and `allow_attack_priority` is true, an overlapping attackable enemy ant takes precedence over an already-selected friendly ant.
    const sim::AntSnapshot* pick_ant_for_action(const sim::WorldState& world, int32_t world_x, int32_t world_y,
                                                PanelMode panel, bool allow_attack_priority) const;
    /// Shared cursor evaluation used by evaluate_cursor() (`shift = false`) and pointer_click() (respecting `shift` for friendly toggle).
    CursorType evaluate_cursor_with_shift(int32_t screen_x, int32_t screen_y,
                                          const sim::WorldState& world,
                                          const sim::Grid& grid,
                                          const ViewportCamera& camera,
                                          bool shift) const;

    // Last known pointer position (drives the hover art of the animation-based controls)
    int32_t mouse_x_{-1};
    int32_t mouse_y_{-1};

    // Marquee drag selection
    health::Setting health_{};           // tweak: the original starts with the digits off
    health::When health_resume_{health::When::Hurt};     // what Ctrl+L brings back after Off
    bool is_dragging_{false};
    bool shift_held_{false};
    int32_t drag_start_x_{0};
    int32_t drag_start_y_{0};
    int32_t drag_curr_x_{0};
    int32_t drag_curr_y_{0};

    // Hatch & Incubation
    enum class HillPlacement { None, Rally, Queue };
    HillPlacement placement_{HillPlacement::None};
    LayoutRect placement_button(HillPlacement mode) const noexcept;
    void render_placement_buttons(IRenderer& renderer) const;
    UIButton hatch_button_{};

    // Action buttons
    UIButton move_pedestal_button_{};
    UIButton ability_pedestal_button_{};
    UIButton stop_button_{};
    UIButton send_to_button_{};
    UIButton team_button_{};
    UIButton team_up_button_{};
    bool is_on_team_{false};

    // Command panel pedestals: left slot (Move / Ally / Hatch) and right slot (ability), original transition chains
    // Minimap terrain speckle (palette indices, 119x91), regenerated when the map size changes
    std::vector<uint8_t> radar_terrain_;
    uint32_t radar_map_w_{0};
    uint32_t radar_map_h_{0};
    std::vector<uint8_t> radar_3d_base_rgba_;
    uint32_t radar_3d_cache_w_{0};
    uint32_t radar_3d_cache_h_{0};
    uint32_t radar_3d_map_w_{0};
    uint32_t radar_3d_map_h_{0};
    uint64_t radar_3d_terrain_hash_{0};
    struct RadarAntDot {
        int32_t x{0};
        int32_t y{0};
        uint8_t team{0};
    };
    std::vector<uint8_t> radar_3d_frame_rgba_;
    std::vector<uint16_t> radar_3d_vis_obj_;
    std::vector<RadarAntDot> radar_3d_visible_ants_;
    uint64_t radar_3d_frame_rev_{0};
    uint64_t radar_3d_frame_tick_{0};
    uint64_t radar_3d_frame_ants_hash_{0};
    uint64_t radar_3d_frame_custom_hash_{0};
    uint32_t radar_3d_frame_time_ms_{0};
    size_t radar_3d_frame_fog_size_{0};
    size_t radar_3d_frame_plants_count_{0};
    size_t radar_3d_frame_hills_count_{0};
    std::array<uint8_t, sim::MAX_PLAYERS> radar_3d_frame_alliances_{};
    std::array<uint8_t, sim::MAX_PLAYERS> radar_3d_frame_alliance_masks_{};
    uint8_t radar_3d_frame_local_player_{0};
    bool radar_3d_frame_fog_{false};
    bool radar_3d_frame_fog_tactical_{false};
    bool radar_3d_frame_valid_{false};

    PedestalSlot left_pedestal_;
    PedestalSlot right_pedestal_;
    ClassicCorner classic_corner_;    // the Classic look's corner with the Fullscreen button (cut from the original's sprites when first drawn)
    bool classic_corner_built_{false};
    UIButton fullscreen_button_{};
    bool fullscreen_on_{false};
    uint32_t fullscreen_clicks_{0};
    uint32_t (*ticks_fn_)(){nullptr}; // millisecond clock (SDL_GetTicks when null); tests inject a fixed clock

    // Chat text input state
    std::string chat_input_{};
    uint32_t chat_focus_ms_{0};                   // when the chat edit control got the focus: the origin of its caret's blinking
    std::string player_name_{"Player"};
    std::array<std::string, 4> team_names_{};
    uint8_t roster_mask_{0x0F};

    // News Flash FIFO queue
    StatusLine status_line_{};
    bool status_is_selection_{false};
    // A selection change decides the status text at the next update(): 6..11 for exactly one own ant, 12 for several, otherwise
    // the text is cleared (SetPanelMode, Ants.exe FUN_01027f07). Every selection change posts it, the additions and removals with
    // shift included (they pass 0 as the last argument); the death of a selected ant and the alliance refresh keep the text.
    bool selection_status_pending_{false};
    void apply_selection_status(const sim::WorldState& world);
    // FUN_0100cd40 (the last act of every power-up pick-up, FUN_01020cdb, at 0x1020dd2; it plays no sound): when the picking ant is the local player's and selected ([ant + 0x50]), the panel is
    // rebuilt (SetPanelMode 3, or 4 when the stored panel is not 3), which posts the text of the type the lone ant is (string 12 for a group) and raises BOTH command pedestals
    // (FUN_01028360(1, 1, kind, 1, 0, 1): the slot states [54f8] and [54fc] go back to 1, a latch of either is released). Every pick-up does it, also one that changes nothing about the ant: its
    // own type again, or the type that the level already makes of a worker. The pick-up is seen as the rising edge of the ant's action 4 (the only SetAction call that pushes 4 is the one at 0x1020d2a, in the same
    // call), so what is remembered is the action of each selected own ant at the last update.
    std::vector<std::pair<uint32_t, uint8_t>> selected_actions_;
    void check_selected_pickups(const sim::WorldState& world);
    // The voices of the ordering commands and the status text that goes with them (Ants.exe FUN_0101b5f9 / FUN_0101b67b /
    // FUN_0101b711 / FUN_0101b78a)
    uint32_t voice_rand() noexcept;
    void voice_ready(sim::AntType type);                               // the ant that was selected answers
    void voice_go(sim::AntType type);                                  // move order: "On my way." / "Movin' out." / "Here I go..."
    void voice_attack(sim::AntType type);                              // attack order: "Attack!"
    void voice_special(sim::AntType type, size_t ants_ordered);        // special order: text only for exactly one thief or fire ant
    void render_status_line(IRenderer& renderer) const;
    void push_chat_entry(std::string header, const std::string& message, uint8_t header_color, bool team_only = false, bool is_news = false);
    void layout_chat_entry(ChatEntry& entry, int32_t top) const;
    void append_chat_display_lines(const ChatEntry& entry);
    void relayout_chat(int32_t old_view_h = -1);
    void update_chat_tasks();
    void chat_scroll_by(int32_t delta) noexcept;
    void start_chat_drag(int32_t x, int32_t y);
    void move_chat_drag(int32_t x, int32_t y);
    void end_chat_drag() noexcept;
    void render_chat_log(IRenderer& renderer);

    // Minimap drag navigation state
    bool is_radar_dragging_{false};
    bool view_only_{false};                     // a replay or live spectate: read-only (only anthill egg inspection can be clicked)
    bool view_only_pressed_{false};             // left mouse press began on the map in view-only mode (for click-to-inspect anthill)
    int32_t view_only_press_x_{0};
    int32_t view_only_press_y_{0};
    bool ring_shown_{false};                    // the ring of the camera's busiest place on the minimap (set_camera_ring)
    int32_t ring_x_{0};
    int32_t ring_y_{0};
    bool ring_solid_{true};

    // Top Header Buttons
    UIButton help_button_{};
    UIButton options_button_{};
    UIButton quit_button_{};

    // Dialog & Modal State
    bool show_match_start_modal_{false};
    uint32_t match_start_modal_ticks_{0};                // 50 ms steps since the dialog opened (update)
    bool match_start_modal_until_dismissed_{false};      // a match of the network: the dialog does not close by itself (its first turn closes it, dismiss_match_start_modal)
    bool match_countdown_{false};                        // protocol 21: the dialog is the countdown card (start_match_countdown)
    int64_t match_countdown_left_ms_{0};
    std::array<CountdownSeat, 4> countdown_seats_{};
    bool countdown_button_pressed_{false};               // the native game's Fullscreen button of the card is held
    bool look_dragging_{false};                          // the countdown: the left button is held on the map and the view follows it (handle_countdown_mouse_down)
    int32_t look_x_{0};                                  // (where the drag's last move was)
    int32_t look_y_{0};
    bool swallow_release_{false};                        // the card closed in a drag: the release of that button does nothing
    int32_t card_look_{0};                               // how see-through the card is drawn now, 0 (solid) .. 255 (the most see-through)
    uint32_t card_rest_steps_{UINT32_MAX};               // 50 ms steps since the view last moved
    bool card_new_look_{false};                          // the card was drawn in the new look at the last frame (its place is the new card's)
    double card_output_scale_{1.0};                      // ... and the device pixels to a canvas pixel that it was drawn at
    std::function<void()> on_fullscreen_{nullptr};

    bool show_quit_dialog_{false};
    UIButton yes_button_{};
    UIButton no_button_{};
    std::function<void()> on_quit_{nullptr};
    std::function<void()> on_menu_request_{nullptr};

    AllianceDialog alliance_dialog_{AllianceDialog::None};
    uint8_t alliance_other_{255};
    bool alliance_replaces_team_{false};         // Invitation: accepting ends the invitee's present team (string 2): the team is broken first
    std::string alliance_text_;
    UIButton alliance_button_a_{};               // Accept / Withdraw / Yes
    UIButton alliance_button_b_{};               // Decline / No
    /// What a confirmed BreakConfirm goes on with (the callbacks FUN_0100c838 and FUN_01020076 of the original)
    struct PendingBreak {
        enum class Action : uint8_t { None, Invite, Attack };
        Action action{Action::None};
        uint8_t target{255};
        sim::TileCoord tile{};
        std::vector<uint32_t> ants;
    };
    PendingBreak pending_break_;
    uint8_t suppressed_invite_from_{255};        // an offer that was just answered: its question does not come back until the simulation has cleared it
    uint8_t suppressed_wait_for_{255};           // the same for the waiting dialog of an offer that was just withdrawn
    uint32_t issue_group_order(sim::SimulationEngine& sim, sim::TileCoord tile, bool special, bool attack, const std::vector<uint32_t>& targets);
    /// What the commands of one click came to (submit_in_chunks): the ants that needed an order (the sum of the commands'), the ack ant of the first command that had any
    /// (0 when its ant refused), and how many of the named ants were left out for the click's budget
    struct ChunkedResult {
        uint32_t needing_order{0};
        uint32_t ack_ant{0};
        bool voiced{false};
        size_t left_out{0};
    };
    /// Sends the first kMaxAntsPerClick of `ants` in the selection order as commands of `proto` (its type, issuer and tile) of at most sim::kMaxCommandAnts ants each
    ChunkedResult submit_in_chunks(sim::SimulationEngine& sim, sim::Command proto, const std::vector<uint32_t>& ants);
    /// The status line of a click that left ants out: "Only N ants ordered."
    void post_click_limit(size_t ordered);

    bool show_quick_help_{false};
    ScreenButton quick_help_return_{ButtonRect{529, 437, 98, 26}, ButtonRect{527, 437, 97, 24}};      // the pictures qh_return1 / 2 and qh_return3 (the hit test is the rectangle of the picture that shows)

    // The original's options and where they are written
    OptionsState options_;
    bool menu_latched_{false};
    ConfigStore* config_store_{nullptr};
    const HotkeyMap* hotkeys_{nullptr};
    void apply_option(OptionSetting setting, bool save = true);
    uint32_t clock_ms() const noexcept { return ticks_fn_ ? ticks_fn_() : ants::app::sdl::ticks_ms(); }
    uint32_t voice_seed_{0x2545F491u};      // the original's rand() for the choice of a voice; never feeds the simulation
    std::function<void(int32_t)> on_sfx_volume_{nullptr};
    std::function<void(int32_t)> on_music_volume_{nullptr};
    std::function<void(uint32_t)> on_play_sfx_{nullptr};
    std::function<void(int32_t, int32_t)> on_spawn_click_marker_{nullptr};
    mutable CursorType current_cursor_{CursorType::Normal};
    bool modern_3d_hud_{false};
    bool hud_3d_pointer_captured_{false};
    bool pointer_is_touch_{false};
    int32_t viewport_css_w_{0};
    hud_3d::Hud3D hud_3d_{};
    CustomTeamColors custom_team_colors_{};
    std::function<void(const hud_3d::ReplayDockCommand&)> on_replay_dock_command_{nullptr};

    // Tactical ping state & rendering helpers
    void render_tactical_pings(IRenderer& renderer, const ViewportCamera& camera) const;
    void render_ping_wheel(IRenderer& renderer) const;
    void render_radar_pings(IRenderer& renderer, int32_t rx, int32_t ry, int32_t rw, int32_t rh,
                            int64_t world_w_px, int64_t world_h_px) const;
    void render_radar_attack_alerts(IRenderer& renderer, int32_t rx, int32_t ry, int32_t rw, int32_t rh,
                                    int64_t world_w_px, int64_t world_h_px, bool modern_3d) const;
    std::vector<TacticalPing> tactical_pings_;
    PingWheelState ping_wheel_{};
    bool quick_ping_armed_{false};
    bool edge_scroll_disabled_{false};
    bool minimap_pan_locked_{false};
    uint64_t ping_clock_ms_{0};
    std::function<void(PingKind, float, float)> ping_cb_{nullptr};

    // Minimap under-attack alert tracker & animation clock (Issue #239)
    AttackAlertTracker attack_alerts_{};
    uint64_t attack_alert_clock_ms_{0};
    bool attack_alert_clock_external_{false};
};

} // namespace ants::app
