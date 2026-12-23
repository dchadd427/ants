// The Application's side of the network layer's events and of the start of a network match (application.hpp): what the room's events do to the screens, the match that begins on this machine, and the
// countdown card that a room of two or more people opens it with (network protocol 21, docs/VIEW_AND_HUD.md "The countdown card"). The match itself never depends on the card: the host holds the first
// turn, the card is the wait made visible, with the chat open.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <random>

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_names.hpp"
#include "ants_app/application.hpp"
#include "ants_app/countdown_card.hpp"
#include "ants_app/connections_overlay.hpp"
#include "ants_app/latency_corner.hpp"
#include "ants_app/net_overlay.hpp"
#include "ants_app/page_layout.hpp"
#include "ants_net/address.hpp"

namespace ants::app {

namespace {

/// How many of the newest lines of the waiting room the application hands the 16:9 setup screen's chat box: the box shows at most a handful of rows (its lines are wrapped to it and the newest stand
/// at its bottom), so the screen is spared the wrapping of the 200 lines that the room keeps
constexpr size_t kChatBoxLines = 16;

/// The text of a line of the waiting room as the chat box shows it: "Name: text" (a seat that has no name yet: "Seat N"), a room's own notice (ChatLine::notice) is its text alone
std::string chat_box_text(const net::ChatLine& line) {
    if (line.notice()) return line.text;
    return (line.name.empty() ? "Seat " + std::to_string(static_cast<unsigned>(line.seat) + 1u) : line.name) + ": " + line.text;
}

#if !defined(__EMSCRIPTEN__)
ui_3d::HubClientPlatform parse_hub_platform(const std::string& p) noexcept {
    if (p == "web" || p == "browser") return ui_3d::HubClientPlatform::Web;
    if (p == "desktop" || p == "native" || p == "windows" || p == "macos" || p == "linux") {
        return ui_3d::HubClientPlatform::Desktop;
    }
    return ui_3d::HubClientPlatform::Unknown;
}

std::string format_hhmm(int64_t ts_ms) {
    if (ts_ms <= 0) return {};
    const std::time_t sec = static_cast<std::time_t>(ts_ms / 1000);
    std::tm tm_buf{};
#if defined(_WIN32)
    if (localtime_s(&tm_buf, &sec) != 0) return {};
#else
    if (localtime_r(&sec, &tm_buf) == nullptr) return {};
#endif
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
    return std::string(buf);
}

std::string format_map_title_clean(const std::string& map_file) {
    if (map_file.empty()) return "TREASURE";
    const size_t slash = map_file.find_last_of("/\\");
    std::string stem = (slash == std::string::npos) ? map_file : map_file.substr(slash + 1u);
    if (stem.size() >= 4u) {
        std::string tail = stem.substr(stem.size() - 4u);
        for (char& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (tail == ".lvl") stem.resize(stem.size() - 4u);
    }
    for (char& ch : stem) {
        if (ch == '_' || ch == '-') ch = ' ';
        else ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return stem.empty() ? std::string("TREASURE") : stem;
}

std::string format_live_match_summary(const LiveMatchEntry& m) {
    if (!m.players.empty() && m.players.size() == m.scores.size()) {
        std::string out;
        for (size_t i = 0; i < m.players.size(); ++i) {
            if (i > 0u) out += " vs ";
            out += m.players[i] + " " + std::to_string(m.scores[i]);
        }
        return out;
    }
    const size_t n = std::max<size_t>(2u, m.players.size());
    return "Match in progress - " + std::to_string(n) + " Players";
}

ui_3d::LobbyDirectoryView build_lobby_directory_view(const LobbyDirectorySnapshot& dir, const HubSnapshot& hub) {
    ui_3d::LobbyDirectoryView view{};
    view.loading = dir.loading && !dir.loaded;
    view.error_text = dir.ok ? std::string() : dir.error;
    view.next_host_slot = static_cast<uint32_t>(std::max(1, dir.layout.first_available_slot));
    view.open_count = static_cast<uint32_t>(std::max(0, dir.layout.open_public_count));
    auto host_platform_of = [&](const std::string& host_name) -> ui_3d::HubClientPlatform {
        if (host_name.empty()) return ui_3d::HubClientPlatform::Unknown;
        for (const HubOnlinePlayer& p : hub.players) {
            if (p.name == host_name && !p.platform.empty()) return parse_hub_platform(p.platform);
        }
        return ui_3d::HubClientPlatform::Unknown;
    };
    std::vector<const LobbyEntry*> pub_rooms;
    std::vector<const LobbyEntry*> priv_rooms;
    for (const LobbyEntry& e : dir.layout.lobbies) {
        if (e.is_private) priv_rooms.push_back(&e);
        else pub_rooms.push_back(&e);
    }
    auto by_lobby_slot = [](const LobbyEntry* a, const LobbyEntry* b) { return a->slot < b->slot; };
    std::sort(pub_rooms.begin(), pub_rooms.end(), by_lobby_slot);
    std::sort(priv_rooms.begin(), priv_rooms.end(), by_lobby_slot);
    auto push_lobby_card = [&](const LobbyEntry& e, ui_3d::LobbyCardKind kind) {
        ui_3d::LobbyCardView card{};
        card.kind = kind;
        card.slot_number = static_cast<uint32_t>(std::max(1, e.slot));
        card.room_code = e.is_private ? std::string() : e.code;
        card.room_title = e.is_private ? std::string() : e.title;
        card.map_file = e.map;
        card.map_title = format_map_title_clean(e.map);
        card.host_name = e.host;
        card.host_platform = host_platform_of(e.host);
        card.people = static_cast<uint8_t>(std::clamp(e.people, 0, 4));
        card.capacity = static_cast<uint8_t>(std::clamp(e.size, 2, 4));
        card.game_mode = (e.mode == "187") ? uint8_t{1} : uint8_t{0};
        card.fog_of_war = e.fog;
        card.minutes = (e.age_seconds >= 60) ? static_cast<uint32_t>(e.age_seconds / 60) : 0u;
        for (uint8_t s = 0; s < 4; ++s) {
            card.seat_occupied[s] = (s < card.people);
            card.seat_colors[s] = s;
        }
        view.cards.push_back(std::move(card));
    };
    for (const LobbyEntry* e : pub_rooms) push_lobby_card(*e, ui_3d::LobbyCardKind::OpenPublic);
    for (const LobbyEntry* e : priv_rooms) push_lobby_card(*e, ui_3d::LobbyCardKind::LockedPrivate);

    std::vector<const LiveMatchEntry*> live_sorted;
    live_sorted.reserve(dir.layout.live.size());
    for (const LiveMatchEntry& m : dir.layout.live) live_sorted.push_back(&m);
    std::sort(live_sorted.begin(), live_sorted.end(), [](const LiveMatchEntry* a, const LiveMatchEntry* b) { return a->slot < b->slot; });
    for (const LiveMatchEntry* m : live_sorted) {
        ui_3d::LobbyCardView card{};
        card.kind = ui_3d::LobbyCardKind::LiveMatch;
        card.slot_number = static_cast<uint32_t>(std::max(1, m->slot));
        card.room_code = m->id;
        card.room_title = m->title;
        card.map_file = m->map;
        card.map_title = format_map_title_clean(m->map);
        card.people = static_cast<uint8_t>(std::clamp<size_t>(m->players.size(), 0u, 4u));
        card.capacity = 4u;
        card.game_mode = (m->mode == "187") ? uint8_t{1} : uint8_t{0};
        card.elapsed_seconds = static_cast<uint32_t>(std::max(0, m->seconds));
        card.live_summary = format_live_match_summary(*m);
        view.cards.push_back(std::move(card));
    }
    view.active_count = static_cast<uint32_t>(view.cards.size());
    return view;
}
#endif

}  // anonymous namespace

void Application::handle_net_events() {
    if (!net_) return;
    for (const std::string& text : room_chat_log_.take({}, static_cast<uint32_t>(net_time_ms_))) std::cerr << "[Application] Room chat: " << text << std::endl;      // (the count of the lines that the log left out, once the budget allows it)
    for (const net::NetGame::Event& ev : net_->take_events()) {
        switch (ev.type) {
            case net::NetGame::Event::Type::StartRequested:
                map_select_.lock();                                  // the start is on (a host's START locks the screen itself; the leader's START is answered by this Start): nothing more to press
                net_load_match();
                break;
            case net::NetGame::Event::Type::Begun:
                net_begin_match(ev.rejoin, ev.countdown_seconds);
                break;
            case net::NetGame::Event::Type::Cancelled:               // the start failed: back in the room, the host's controls work again
                map_select_.unlock();
                for (const ai::BotSpec& spec : fill_specs_) net_->remove_bot(spec.seat);      // the room is as it was before the START: the bots that it seated go again
                fill_specs_.clear();
                break;
            case net::NetGame::Event::Type::RoomChanged:             // (protocol 14) a player that the leader moved takes the bot that was for its color: NetGame moves it in its plan when the room shows the
                if (net_->is_leader() || net_->is_host()) config_.fill_bots = net_->fill_bots();      // move, and the application's copy of the plan, which the footer of the setup screen shows, follows
                if (net_->my_seat() < sim::MAX_PLAYERS) local_player_id_ = net_->my_seat();
                break;
            case net::NetGame::Event::Type::Chat: {
                const auto lines = net_->take_pregame_chat();
                if (state_ == AppState::MapSelect && use_ui_3d() &&
                    std::any_of(lines.begin(), lines.end(), [](const net::ChatLine& line) { return line.ready_reminder; }) &&
                    map_select_3d_.receive_ready_reminder()) {
                    audio_mixer_.play_sfx(kLobbyReadyReminder, 0.90f, 230, false, 0);
                }
                for (const std::string& text : room_chat_log_.take(lines, static_cast<uint32_t>(net_time_ms_))) {
                    std::cerr << "[Application] Room chat: " << text << std::endl;
                }
                break;
            }
            case net::NetGame::Event::Type::HostLeft:                // the host is gone and no other machine could take over (or the server dropped this player for being away)
                net_notice_ = net_->status_text();                   // the reason, as the network layer says it: "The connection to the other players was lost." or "You were away too long ..."
                std::cerr << "[Application] " << net_notice_ << std::endl;                    // (for the scripts that run a headless client: nothing else says it)
                if (state_ == AppState::Playing && !scorecard_.is_open()) {
                    if (menu_enabled_) {
                        return_to_start_menu(net_notice_);                   // (the net is gone: the rest of the events belong to it)
                        return;
                    }
                    return_to_map_select();
                }
                break;
            case net::NetGame::Event::Type::Desync:
                std::cerr << "[Application] The network match is out of sync (turn " << net_->turns_executed() << ")" << std::endl;
                break;
            default:
                break;                                        // the rest of the room is shown by sync_room_view, the match by the overlay and the chat log
        }
    }
}

// Everybody has loaded: the match runs here from now on.
void Application::net_begin_match(bool rejoin, uint8_t countdown_seconds) {
    local_player_id_ = net_->my_seat();
    hud_.set_command_sink(net_.get());
    close_room_chat();
    enter_match(rejoin);
    // The match's chat log starts with what was said in the waiting room (protocol 11: the lobby kept the last 200 lines, this player's own among them): the people of a room who talked
    // before the START find their talk in the log of the match. The room's own notices ("Bots cannot play with Fog of War.") were for the setup screen and are not repeated. A machine that
    // rejoins has no waiting room behind it (and its second begin, after a server that lost the last turns, must not say the old lines again).
    for (const net::ChatLine& line : net_->pregame_chat()) {
        if (rejoin) break;
        if (line.notice()) continue;
        // (under the name that the sender had when it spoke: the seat may have another player now, a player who left and a newcomer who took the seat)
        const std::string name = !line.name.empty() ? line.name : (line.seat < sim::MAX_PLAYERS ? sim_.get_player_name(line.seat) : std::string());
        hud_.receive_chat_message(line.seat, name, line.text, false, sim_.get_world_state());
    }
    start_net_bots();
    if (!rejoin && countdown_seconds > 0) begin_net_countdown(countdown_seconds);
}

// The countdown card (protocol 21): the host holds the first turn `seconds` after the Begin that this machine has just received, so the count runs from here, on this machine's own clock (net_time_ms_ is the
// frames' time, which the page's wake-ups keep up while the tab is hidden): the match itself does not depend on it, the first turn comes when it comes and closes the card (post_tick). The people of the
// room and the computer players come from the Start that every machine holds, so every machine shows the same colors.
void Application::begin_net_countdown(uint8_t seconds) {
    std::array<CountdownSeat, 4> seats{};
    const net::StartMsg& start = net_->start_info();
    for (uint8_t seat = 0; seat < sim::MAX_PLAYERS; ++seat) {
        seats[seat].plays = (start.roster & (1u << seat)) != 0;
        seats[seat].name = start.names[seat];
        seats[seat].computer = seats[seat].plays && ai::is_reserved_bot_name(start.names[seat]);
        seats[seat].shows_ping = seats[seat].plays && !seats[seat].computer;           // (a person's row says the round trip, or that there is none yet)
    }
    countdown_deadline_ms_ = net_time_ms_ + static_cast<double>(seconds) * 1000.0;
    countdown_status_shown_ = -1;
    hud_.start_match_countdown(static_cast<int64_t>(seconds) * 1000, seats);
    tick_net_countdown();
}

// The countdown card of a game on this computer (--start-card-seconds): the same card as a room's, the people who play come from the roster and the computer players from --bot. It is counted in the 50 ms steps
// of the dialog's clock (update_simulation), so what it says is the real time that the simulation waits, and it closes itself at 0: tick 0 runs on the step after, as it does after the plain dialog.
void Application::begin_local_countdown(uint8_t roster, uint32_t seconds) {
    std::array<CountdownSeat, 4> seats{};
    const std::array<std::string, 4> names = local_team_names();
    for (uint8_t seat = 0; seat < sim::MAX_PLAYERS; ++seat) {
        seats[seat].plays = (roster & (1u << seat)) != 0;
        seats[seat].name = seat == local_player_id_ && !player_name_.empty() ? player_name_ : names[seat];     // your own row shows the name you typed
        for (const ai::BotSpec& bot : config_.bots) seats[seat].computer = seats[seat].computer || (seats[seat].plays && bot.seat == seat);
    }
    local_countdown_ms_ = static_cast<int64_t>(seconds) * 1000;
    countdown_status_shown_ = -1;
    hud_.start_match_countdown(local_countdown_ms_, seats);
    tick_local_countdown();
}

void Application::tick_local_countdown() {
    if (local_countdown_ms_ < 0) return;
    if (!hud_.is_match_countdown_active()) {                 // the match was left, or the card was closed
        local_countdown_ms_ = -1;
        countdown_status_shown_ = -1;
        return;
    }
    const int32_t shown = countdown_seconds_shown(local_countdown_ms_);
    hud_.set_match_countdown_left_ms(local_countdown_ms_);
    if (shown != countdown_status_shown_) {
        countdown_status_shown_ = shown;
        hud_.post_status(shown > 0 ? "Match starts in " + std::to_string(shown) + " s" : std::string("Starting..."));
    }
    if (local_countdown_ms_ == 0) {                          // the last step has been shown: the card closes and the first tick runs on the next step
        hud_.dismiss_match_start_modal();
        local_countdown_ms_ = -1;
        countdown_status_shown_ = -1;
        return;
    }
    local_countdown_ms_ = std::max<int64_t>(0, local_countdown_ms_ - static_cast<int64_t>(sim::TICK_MS));
}

void Application::tick_net_countdown() {
    if (countdown_deadline_ms_ < 0.0) return;
    if (!hud_.is_match_countdown_active()) {                 // the first turn has run, a seat was lost (the pause closes the dialog for good), or the match is left
        countdown_deadline_ms_ = -1.0;
        countdown_status_shown_ = -1;
        return;
    }
    const int64_t left = std::max<int64_t>(0, static_cast<int64_t>(std::ceil(countdown_deadline_ms_ - net_time_ms_)));
    hud_.set_match_countdown_left_ms(left);
    if (net_ != nullptr) {                                   // the round trip of each person to the server (protocol 31: the server measures it and tells everybody, including this player's own seat; local ping_ms() is fallback only before the first broadcast)
        const std::optional<uint32_t> own = net_->ping_ms();
        for (uint8_t seat = 0; seat < sim::MAX_PLAYERS; ++seat) {
            const int32_t ms = displayed_seat_ping_ms(net_->peer_rtt_ms(seat), seat == net_->my_seat(), own);
            hud_.set_countdown_ping(seat, ms);
        }
    }
    const int32_t shown = countdown_seconds_shown(left);
    if (shown != countdown_status_shown_) {                  // the status line lives 5 s: it is said again at every second
        countdown_status_shown_ = shown;
        hud_.post_status(shown > 0 ? "Match starts in " + std::to_string(shown) + " s" : std::string("Starting..."));
    }
}

int32_t Application::countdown_seconds_left() const noexcept {
    return hud_.is_match_countdown_active() ? countdown_seconds_shown(hud_.match_countdown_left_ms()) : -1;
}

LayoutRect Application::web_countdown_button() const noexcept {
    return hud_.countdown_button_rect().moved(picture_.x, picture_.y);
}

// The HUD's Fullscreen button for the page (ants_probe 70 - 76, web/hud_fullscreen.js): 70 - 73: the place of the button, x, y, width and height in the canvas's pixels (-1 when a click on it would
// not act: outside a match, with a window or the card up, or in a picture that has no such button), 74: 1 while the game is full screen (the button's picture is the one that leaves), 75: 1 while the pointer
// is on the button or holds it (the page asks at the click: the pointer lock of a fullscreen page gives the page no coordinates), 76: how many times the button has acted. Anything else: -1.
int Application::hud_probe(int what) const noexcept {
    const bool there = match_running() && hud_.fullscreen_button_active();
    const LayoutRect button = hud_.fullscreen_button().w > 0 ? LayoutRect{hud_.fullscreen_button().x, hud_.fullscreen_button().y, hud_.fullscreen_button().w, hud_.fullscreen_button().h}.moved(picture_.x, picture_.y) : LayoutRect{};
    switch (what) {
        case 70: return there ? button.x : -1;
        case 71: return there ? button.y : -1;
        case 72: return there ? button.w : -1;
        case 73: return there ? button.h : -1;
        case 74: return hud_.fullscreen_state() ? 1 : 0;
        case 75: return there && (hud_.fullscreen_button().is_hovered || hud_.fullscreen_button().is_pressed) ? 1 : 0;
        case 76: return static_cast<int>(hud_.fullscreen_clicks() & 0x7fffffffu);
        default: return -1;
    }
}

// The countdown card for the page (ants_probe 60 - 69, web/countdown_button.js): 60: the seconds that the countdown has left, rounded up (-1 when no card is up), 61 - 64: the place of the Fullscreen
// button on the card, x, y, width and height in the canvas's pixels (the page lays its own button over it), 65: the lines of the match's chat log (-1 outside a match: the browser check reads what the other
// player said), 66: how much of itself the card's button part keeps while the player looks round the map (0 .. 255), 67: the card's bottom edge, 68: the bottom of what lies above the button (the rows,
// the count) and 69: the card's width, in the canvas's pixels (the button keeps inside the card and clear of what lies above it). Anything else: -1.
int Application::countdown_probe(int what) const noexcept {
    switch (what) {
        case 60: return countdown_seconds_left();
        case 61: return web_countdown_button().x;
        case 62: return web_countdown_button().y;
        case 63: return web_countdown_button().w;
        case 64: return web_countdown_button().h;
        case 65: return match_running() ? static_cast<int>(hud_.get_chat_log().size()) : -1;
        case 66: return hud_.is_match_countdown_active() ? hud_.countdown_card_opacity() : -1;
        case 67: return hud_.is_match_countdown_active() ? hud_.countdown_card_bottom() + picture_.y : -1;
        case 68: return hud_.is_match_countdown_active() ? hud_.countdown_content_bottom() + picture_.y : -1;
        case 69: return hud_.is_match_countdown_active() ? hud_.countdown_card_width() : -1;
        default: return -1;
    }
}

// ------------------------------------------------------------------------------------------------
// Network play (docs/NETWORK_PORT.md): the setup screen is the room, the lock-step runner drives the ticks
// ------------------------------------------------------------------------------------------------

void Application::pump_network(float dt, double gap_seconds) {
    room_chat_.end_of_frame();                                   // (the text event of the T that opened the chat input has been dealt with: it came in the same batch of events)
    if (menu_enabled_) {
        update_start_menu(dt);                                   // the start menu's clock, what it asked for and its connection (application_menu.cpp)
    } else if (menu_conn_.stage != MenuConnection::Stage::None) {
        menu_conn_.elapsed_ms += static_cast<double>(dt) * 1000.0;
        pump_menu_connection();
    }
    if (state_ == AppState::MapSelect && use_ui_3d() && !launch_sync_active()) {
        const ui_3d::MapSelect3DAction pending = map_select_3d_.take_pending_action();
        if (pending.kind != ui_3d::MapSelect3DActionKind::None) apply_map_select_3d_action(pending);
    }
    if (!net_ || !net_->active()) {
        if (launch_sync_active()) sync_launch_sync_3d();
        seat_told_ = 255;                                        // (the session is over: the next one tells its seat again)
        return;
    }
    if (replay_mode_) {
        // Playing back the finished match's POTG / Watch clip: keep frozen `net_` metadata intact for
        // post-match Back to Lobby / Back to Room, without letting late packets mutate `sim_`.
        return;
    }
    net_->set_prediction_suspended(page_hidden_ || background_stepping_);   // a hidden page shows nothing: its match is stepped by the wake-ups, and the prediction would be work for no picture
    net_->set_chat_status_mirror(room_chat_box() == nullptr);   // (the lines of the room go to the chat box of the 16:9 setup screen when it has one, to the status line otherwise)
    net_time_ms_ += static_cast<double>(dt) * 1000.0;
    net_->update(static_cast<uint32_t>(net_time_ms_));        // (the connection is read here: whatever waited counts as heard)
    if (gap_seconds > 0.0) net_->note_gap(static_cast<uint32_t>(std::min(gap_seconds * 1000.0, 4.0e9)));   // a host that said nothing has been silent for the gap too
    handle_net_events();
    poll_map_fetch();                                            // (application_maps.cpp)
    if (!net_) return;                                           // (a lost game brought the player back to the start menu, which let go of the net)
    track_net_state();
    note_seat();
    // The "Get ready to play!" dialog gives way to a pause (a seat lost before the first turn holds the match): it would hide the overlay and the vote block. It is closed for good.
    if (hud_.is_match_start_modal_active() && net_->phase() == net::NetGame::Phase::Playing && (net_->paused() || net_->pause_info().vote_open)) hud_.dismiss_match_start_modal();
    if (menu_enabled_ && state_ == AppState::MapSelect && (net_->phase() == net::NetGame::Phase::Failed || net_->phase() == net::NetGame::Phase::Over)) {
        return_to_start_menu(net_->status_text());               // the room is dead (the server closed it, the connection is gone): not a room screen that nothing can happen on
        return;
    }
    if (state_ == AppState::MapSelect && net_->active()) {
        sync_room_view();
        if (launch_sync_active()) sync_launch_sync_3d();
        // Public lobby rooms expire from GET /lobbies after 30 min of idle: refresh every 15 min while the leader holds the room open.
        if (net_->phase() == net::NetGame::Phase::Room && net_->is_leader() &&
            net_->room().lobby() && net_->room().is_public() && !net_->room().starting()) {
            const uint32_t now_ms = ants::app::sdl::ticks_ms();
            if (last_public_refresh_ms_ == 0u) {
                last_public_refresh_ms_ = now_ms;
            } else if (static_cast<uint32_t>(now_ms - last_public_refresh_ms_) >= 15u * 60u * 1000u) {
                if (net_->request_visibility(true)) last_public_refresh_ms_ = now_ms;
            }
        } else {
            last_public_refresh_ms_ = 0u;
        }
        // --start-when N (the web front page's card and the headless test clients give it): the leader of a server's room presses START, as a click or the S key would, once N players are in; again every second until the match starts
        // --say TEXT (a test hook): the line is said once, in the waiting room, as soon as two players are there to hear it
        if (!config_.net_say.empty() && !say_sent_ && net_->phase() == net::NetGame::Phase::Room && net_->my_seat() < 4) {
            size_t here = 0;
            for (const auto& slot : net_->room().slots) here += slot.state != net::SlotState::Empty ? 1u : 0u;
            if (here >= 2) say_sent_ = net_->chat(config_.net_say);
        }
        if (config_.net_start_when > 0 && net_->is_leader() && !map_select_.is_locked() && net_time_ms_ - start_when_pressed_ms_ >= 1000.0) {
            size_t players = 0;
            for (const auto& slot : net_->room().slots) players += slot.state != net::SlotState::Empty ? 1u : 0u;
            if (players >= config_.net_start_when) {
                start_when_pressed_ms_ = net_time_ms_;
                map_select_.handle_key_down(SDLK_S);
            }
        }
    }
}

void Application::sync_room_view() {
    if (!net_ || !net_->active()) return;
    MapSelectScreen::RoomView view;
    view.networked = true;
    view.is_host = net_->is_host();
    view.leader = net_->is_leader();                                         // the first player of a server's room: the host's screen with START (protocol 7)
    view.my_seat = net_->my_seat();
    const net::RoomMsg& room = net_->room();
    for (size_t i = 0; i < view.seats.size(); ++i) {
        view.seats[i].occupied = room.slots[i].state != net::SlotState::Empty;
        view.seats[i].name = room.slots[i].name;
        view.seats[i].thumb = static_cast<MapSelectScreen::Thumb>(static_cast<uint8_t>(net_->seat_quality(static_cast<uint8_t>(i))));   // connection quality
    }
    // A guest that has not been welcomed yet has no seat and the room is not known: it shows ITSELF alone (the original's slot 0 is the local machine from the
    // start, with the good thumb; the host's row follows once the connection exists), in the color of its seat (or of the seat it asked for)
    if (net_->phase() == net::NetGame::Phase::Connecting || net_->phase() == net::NetGame::Phase::Failed) {
        for (auto& seat : view.seats) seat = MapSelectScreen::RoomSeat{};
        const uint8_t assigned = net_->my_seat();                              // (known once the host has welcomed it; the requested seat is only a guess before that)
        const uint8_t own = assigned < 4 ? assigned : (config_.net_seat < 4 ? config_.net_seat : (local_player_id_ < 4 ? local_player_id_ : static_cast<uint8_t>(0)));
        view.my_seat = own;
        view.seats[own].occupied = true;
        view.seats[own].name = player_name_;
        view.seats[own].thumb = MapSelectScreen::Thumb::Good;
    }
    view.map_file = room.map_name;                                           // a guest (and the leader of a server's room) shows the host's / the room's choice (an empty name before the first message)
    if (!room.map_name.empty()) {
        view.map_override_path = resolve_local_map_path(room.map_name, 0u);
        view.map_downloading = view.map_override_path.empty() && is_map_fetching(room.map_name);
    }
    if (room_chat_.is_open() && !room_chat_available()) close_room_chat();                      // (the room is gone, or the match has begun: nothing to say it to)
    const SetupChatLayout* chat_box = room_chat_box();
    if (room_chat_.is_open() && chat_box == nullptr) {                                           // (the classic page: while a line is typed the status line shows it, as a typed line: its end, in two lines)
        view.status = room_chat_.text();
        view.status_prefix = RoomChatInput::kPrompt;
        view.status_input = true;
        view.status_caret = room_chat_.caret(static_cast<uint32_t>(net_time_ms_));
    } else {
        view.status = net_->status_text();                                                       // (the 16:9 page: the status line keeps the prompt, the typed line is in the chat box)
    }
    {
        // The leader's prompt says what START will do (the bots of each seat, the teams) in several ways, the longest first: the longest that fits this screen's label is the line
        const std::vector<std::string>& prompts = net_->prompt_texts();
        if (renderer_ && !prompts.empty() && view.status == prompts.front()) {
            view.status = prompts.back();
            for (const std::string& text : prompts) {
                if (map_select_.prompt_fits(*renderer_, text)) {
                    view.status = text;
                    break;
                }
            }
        }
    }
    map_select_.set_room(view);
    // The chat box of the 16:9 page (the Online and Guest variants): the newest lines of the waiting room (names in front, a room's notices as they are, styled by the screen), the line that is
    // typed and the caret. And the foot of the leader's Players' Status box: what fills the empty seats at START (the choice of the host panel / --fill-bots; not with Fog of War, which seats no
    // bots, and not for a guest, who cannot START).
    MapSelectScreen::ChatPanel panel;
    std::string fill_first;
    std::string fill_second;
    if (chat_box != nullptr) {
        panel.visible = true;
        const std::vector<net::ChatLine>& said = net_->pregame_chat();
        for (size_t i = said.size() > kChatBoxLines ? said.size() - kChatBoxLines : 0u; i < said.size(); ++i) {
            panel.lines.push_back(MapSelectScreen::ChatPanel::Line{chat_box_text(said[i]), said[i].notice()});
        }
        panel.typed = room_chat_.text();                                                         // (empty while the input is closed, and the caret is off then)
        panel.caret = room_chat_.caret(static_cast<uint32_t>(net_time_ms_));
        if (map_select_.setup_variant() == SetupVariant::Online) {
            // what START will do with the empty seats and the teams (the choices of the host panel / the command line; not for a guest, who cannot START): each line in its ways, the longest that fits the box
            const net::NetGame::FooterTexts footer = net::NetGame::start_footer(config_.fill_bots, net_->effective_teams(), room, room.fog, net_->room_teams().set);
            const auto pick = [this](const std::vector<std::string>& ways) {
                for (const std::string& text : ways) {
                    if (renderer_ && renderer_->get_text_width(text, FontSize::Px12) <= MapSelectScreen::footer_width()) return text;       // (it fits at the smallest size: the screen draws it as big as it can)
                }
                return ways.empty() ? std::string() : ways.back();
            };
            fill_first = pick(footer.line[0]);
            fill_second = pick(footer.line[1]);
        }
    }
    map_select_.set_chat_panel(std::move(panel));
    map_select_.set_fill_footer(std::move(fill_first), std::move(fill_second));
    if (!net_->is_host() && net_->phase() == net::NetGame::Phase::Room) {
        map_select_.follow_host_choice(room.map_name, room.fog, room.explored_start);
    }
    std::array<net::SlotState, 4> slot_states{};
    if (net_->phase() == net::NetGame::Phase::Connecting || net_->phase() == net::NetGame::Phase::Failed) {
        if (view.my_seat < 4) slot_states[view.my_seat] = view.is_host ? net::SlotState::Host : net::SlotState::Client;
    } else {
        for (size_t i = 0; i < 4; ++i) slot_states[i] = room.slots[i].state;
    }
    map_select_3d_.set_local_seat(view.my_seat);
    map_select_3d_.set_room_view(view);
    map_select_3d_.set_room_slot_states(slot_states);
    {
        ui_3d::LobbyRoomMeta meta{};
        meta.lobby = room.lobby();
        meta.starting = room.starting();
        meta.is_public = room.is_public();
        const std::string code = !current_room_code_.empty() ? current_room_code_ : net_->join_target().room;
        meta.room_code = code;
        meta.room_title = room.room_title;
        meta.lobby_number = static_cast<uint32_t>(std::max(0, parse_room_slot(code)));
        meta.seat_teams = room.seat_teams;
        int unready_count = 0;
        std::string unready_name;
        int launching = 0;
        int participants = 0;
        for (uint8_t s = 0; s < sim::MAX_PLAYERS; ++s) {
            const net::SlotState st = slot_states[s];
            const bool human = (st == net::SlotState::Host || st == net::SlotState::Client);
            const uint8_t plat = room.slots[s].platform;
            ui_3d::LobbySeatMeta& sm = meta.seats[s];
            sm.is_web = human && ((plat & net::kPlatformBrowser) != 0);
            sm.is_desktop = human && !sm.is_web && (plat != 0 || s == view.my_seat);
            sm.is_ready = room.seat_ready(s);
            sm.needs_ready = net_->must_ready(s);
            sm.is_leader = (s == room.leader);
            sm.plan = room.plan[s];
            if (human) {
                ++participants;
                if (room.starting() && !room.seat_in_game(s)) ++launching;
            } else if (room.lobby() && !room.fog && net::plan_fill_level(room.plan[s]) != net::FillLevel::None) {
                ++participants;
            }
            if (sm.needs_ready && !sm.is_ready) {
                ++unready_count;
                if (unready_name.empty()) {
                    unready_name = !room.slots[s].name.empty() ? room.slots[s].name
                                                               : ("Player " + std::to_string(static_cast<unsigned>(s) + 1u));
                }
            }
        }
        if (meta.lobby) {
            if (meta.starting) {
                meta.readiness_hint = launching > 0 ? "Starting - waiting for players..." : "Starting match...";
            } else if (unready_count == 1) {
                meta.readiness_hint = "Waiting for " + unready_name + " to Ready up";
            } else if (unready_count > 1) {
                meta.readiness_hint = "Waiting for " + std::to_string(unready_count) + " players to Ready up";
            } else if (view.leader && participants < 2) {
                meta.readiness_hint = "Add a bot or wait for another player to start";
            }
        }
        map_select_3d_.set_lobby_room_meta(meta);
    }
    map_select_3d_.set_fog_of_war(room.fog, room.explored_start);
    map_select_3d_.set_game_mode(room.mode);
    map_select_3d_.set_locked(map_select_.is_locked());
    if (view.is_host || view.leader) {
        std::array<SeatChoice, 4> seats{};
        for (size_t s = 0; s < 4; ++s) {
            switch (config_.fill_bots.level[s]) {
                case net::FillLevel::Easy:   seats[s] = SeatChoice::Easy; break;
                case net::FillLevel::Medium: seats[s] = SeatChoice::Medium; break;
                case net::FillLevel::Hard:   seats[s] = SeatChoice::Hard; break;
                case net::FillLevel::None:   seats[s] = SeatChoice::Empty; break;
            }
        }
        map_select_3d_.set_seat_choices(seats);
    }
    if (use_ui_3d()) {
        std::vector<ui_3d::RoomChatMessage> msgs;
        const std::vector<net::ChatLine>& said = net_->pregame_chat();
        const size_t start = said.size() > 64 ? (said.size() - 64) : 0u;
        msgs.reserve(said.size() - start);
        for (size_t i = start; i < said.size(); ++i) {
            const net::ChatLine& ln = said[i];
            std::string sender = ln.notice() ? std::string() : (!ln.name.empty() ? ln.name : ("Seat " + std::to_string(static_cast<unsigned>(ln.seat) + 1u)));
            msgs.push_back(ui_3d::RoomChatMessage{std::move(sender), ln.text, ln.notice() ? uint8_t{255} : ln.seat, ln.notice()});
        }
        map_select_3d_.set_network_chat(std::move(msgs));
    }
}

// ---- the setup screen of a room: the chat input (T or a click on the status line), see room_chat.hpp ------------------------------------------------------------

bool Application::room_chat_available() const noexcept {
    return state_ == AppState::MapSelect && net_ && net_->active() && net_->my_seat() < 4 &&
           (net_->phase() == net::NetGame::Phase::Room || net_->phase() == net::NetGame::Phase::Loading);
}

// The chat box of the 16:9 setup screen: the Online variant (the host of a room, the leader of a server's room) and the Guest variant have one (setup_layout.hpp), the classic page has none
const SetupChatLayout* Application::room_chat_box() const noexcept {
    if (state_ != AppState::MapSelect || !net_ || !net_->active() || !wide_setup()) return nullptr;
    const SetupChatLayout& chat = SetupLayout::of(net_->is_host() || net_->is_leader() ? SetupVariant::Online : SetupVariant::Guest).chat;
    return chat.valid() ? &chat : nullptr;
}

void Application::close_room_chat() {
    room_chat_.close();
    room_chat_closed_ms_ = net_time_ms_;                                               // (the guard of the screen's START keys starts here)
}

void Application::room_key_down(SDL_Keycode key, uint16_t modifiers, bool repeat) {
    if (room_chat_.is_open()) {
        if (!room_chat_available()) {
            close_room_chat();                                                         // (nobody to talk to any more: the screen has its keys back)
        } else {
            const RoomChatInput::Result result = room_chat_.on_key(key, modifiers);
            if (result == RoomChatInput::Result::Send) {
                const std::string line = room_chat_.take_line();
                room_chat_closed_ms_ = net_time_ms_;
                if (!line.empty() && net_ && net_->chat(line) && room_chat_box() == nullptr) net_->show_notice("You: " + line);       // (the classic page: the player sees on the status line that it went; the chat box shows the line when the room has relayed it)
            } else if (result == RoomChatInput::Result::Closed) {
                room_chat_closed_ms_ = net_time_ms_;
            }
            return;                                                                    // while the input is open the screen's own keys (S, Q, X, Enter, the arrows) do nothing
        }
    }
    if (!repeat && key == SDLK_T && (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) == 0 && room_chat_available()) {
        room_chat_.open(true);
        return;
    }
    // The key that closed the input is still under the player's finger, or its twin follows (a second Enter, the S of "ss" typed from habit): START is not for those. A key that comes
    // 400 ms after the closing is a new decision. (Leave, the map and the other keys are not held back: they cannot start anything.)
    const bool starts = key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_S;
    if (starts && net_time_ms_ - room_chat_closed_ms_ < RoomChatInput::kGuardMs) return;
    map_select_.handle_key_down(key, repeat);
}

void Application::room_text_input(const std::string& text) {
    room_chat_.on_text(text);
}

bool Application::room_mouse_down(int32_t x, int32_t y, uint8_t button) {
    if (button != SDL_BUTTON_LEFT) return false;
    if (room_chat_.is_open()) {                                                        // a click while the input is open: closes it, sends nothing, and is not the screen's click
        close_room_chat();
        room_chat_press_taken_ = true;
        map_select_.release_buttons();
        // ... and neither is the rest of its click sequence: the closing click may be the first of a double click on START (the player typed, then double clicked START, as one does), whose second
        // press would start the match. The rule of the quick help's closing click (swallow_closing_click): a press that SDL counts as part of the sequence (clicks above 1), or that comes within
        // the double-click time of this one, does nothing; the first press after that is a new click, the screen's. (In every room that has a chat input: a host's too.)
        closing_click_pending_ = true;
        closing_click_ms_ = ants::app::sdl::ticks_ms();
        return true;
    }
    if (!room_chat_available()) return false;
    if (const SetupChatLayout* box = room_chat_box()) {                                // the 16:9 page: the chat box's input box opens the input, and so does a click in its lines
        if (!box->input_box.contains(x, y) && !box->lines.contains(x, y)) return false;
    } else if (x < MapSelectScreen::LABEL_X || x >= MapSelectScreen::LABEL_X + MapSelectScreen::STATUS_W || y < MapSelectScreen::STATUS_Y || y >= MapSelectScreen::STATUS_Y + MapSelectScreen::STATUS_H) {
        return false;                                                                  // the classic page: the status line
    }
    room_chat_.open(false);
    room_chat_press_taken_ = true;                                                     // (the release of the click that opened it is nobody's either)
    return true;
}

bool Application::room_mouse_up(int32_t /*x*/, int32_t /*y*/, uint8_t button) {
    if (button != SDL_BUTTON_LEFT) return false;
    if (!room_chat_press_taken_ && !room_chat_.is_open()) return false;
    room_chat_press_taken_ = false;
    map_select_.release_buttons();                                                     // (a button that was pressed before the input opened does not fire at this release either)
    return true;
}

// START on the leader's screen: the request goes to the server, which starts the match with the players who are in the room if it can. With fewer than two players the
// answer is the host's: the can't-go cue (and nothing else: no message, no change of the screen); the room of the server has no thumbs to wait for.
void Application::net_request_start() {
    if (net_ && use_ui_3d() && net_->is_leader() && net_->room().lobby() && !net_->everyone_ready()) {
        net_->remind_unready();
        return;
    }
    if (net_ && net_->request_start()) return;
    play_effect(sim::SoundID::CantGo);
}

// A press on a player's row of the leader's screen (protocol 14): the player goes to the next color (NetGame::request_move_seat decides, and says nothing when the request is held back).
void Application::net_move_seat(uint8_t seat) {
    if (net_) net_->request_move_seat(seat);
}

// Targeted color move / swap from 3D Match Setup: a direct / LAN host acts immediately via HostLobby::move_seat_as_host,
// while the leader of a server's room sends SeatMoveMsg(from, to, seating_hash).
bool Application::net_move_seat(uint8_t from, uint8_t to) {
    if (!net_) return false;
    if (!net_->is_host()) return net_->request_move_seat(from, to);
    const bool to_was_bot = to < sim::MAX_PLAYERS && net_->room().slots[to].state == net::SlotState::Bot;
    if (!net_->move_seat(from, to)) return false;
    if (to_was_bot) {
        for (ai::BotSpec& b : config_.bots) {
            if (b.seat == to) b.seat = from;
        }
    }
    config_.fill_bots = net_->fill_bots();
    local_player_id_ = net_->my_seat();
    map_select_.set_player_team(local_player_id_);
    map_select_3d_.set_local_seat(local_player_id_);
    sync_room_view();
    return true;
}

// START on the setup screen of a room (host only): the map file's hash goes with the Start message so that every machine checks its own copy.
void Application::net_start_from_setup(const std::string& map_path) {
    if (!net_ || !net_->is_host()) return;
    std::string filename = map_path;
    const size_t slash = filename.find_last_of("/\\");
    if (slash != std::string::npos) filename = filename.substr(slash + 1);
    uint64_t hash = 0;
    if (!net::hash_file(map_path, hash)) {
        std::cerr << "[Application] Cannot read the map file: " << map_path << std::endl;
        return;
    }
    net_->set_map(filename);
    // The host's own START with a fill level (protocol 11): the empty seats get bots first, which this machine runs from the moment the match begins (as for --bot); one player is then
    // enough. With Fog of War nothing is seated (the status line says why). A START that does not go through takes them out again.
    std::vector<uint8_t> filled;
    if (config_.fill_bots.any()) net_->fill_bots(config_.fill_bots, &filled);
    std::random_device rd;
    if (!net_->start_match(static_cast<uint32_t>(rd()), hash)) {
        for (const uint8_t seat : filled) net_->remove_bot(seat);
        play_effect(sim::SoundID::CantGo);                                   // not enough players yet
        return;
    }
    fill_specs_.clear();
    for (const uint8_t seat : filled) {                                      // (each seat's bot has the level of its seat)
        const net::FillLevel level = config_.fill_bots.level[seat];
        fill_specs_.push_back(ai::BotSpec{seat, "standard", level == net::FillLevel::Easy ? ai::Level::Easy : level == net::FillLevel::Hard ? ai::Level::Hard : ai::Level::Medium});
    }
    map_select_.lock();                                                      // START ran: the map and the fog option are fixed (+0x130)
}

// The session is over (the player left, the host left, a match ended and its results were closed): back to the local setup screen.
void Application::net_end_session(const std::string& notice) {
    stop_bots();
    held_since_ms_ = -1.0;
    prev_missing_.clear();
    back_name_.clear();
    vote_press_ = {};
    disconnect_modal_ = false;
    countdown_deadline_ms_ = -1.0;
    countdown_status_shown_ = -1;
    room_chat_.close();
    room_chat_press_taken_ = false;
    fill_specs_.clear();
    set_fill_bots(net::FillPlan{});
    say_sent_ = false;
    current_room_code_.clear();
    last_public_refresh_ms_ = 0u;
    if (net_) net_->leave();
    map_select_3d_.set_lobby_room_meta(ui_3d::LobbyRoomMeta{});
    apply_custom_team_colors(CustomTeamColors{}, false);
    hud_.set_command_sink(nullptr);
    finish_recording();                                       // (a match that was left, or lost, keeps its file when something happened in it)
    hud_.set_roster_mask(0x0F);
    MapSelectScreen::RoomView local;
    local.status = notice;                                    // a notice stays on the setup screen until the next action
    map_select_.set_room(local);
    map_select_.set_chat_panel(MapSelectScreen::ChatPanel{});            // (the local game's screen has no chat box and no fill footer)
    map_select_.set_fill_footer(std::string(), std::string());
    const uint8_t own_team = config_.local_player_id < 4 ? config_.local_player_id : static_cast<uint8_t>(0);      // the local game plays the configured team again, not the seat of the match
    local_player_id_ = own_team;
    map_select_.set_player_team(own_team);
    apply_team_names(config_.team_names, 0x0F);
}

// The lines of a network match (net_overlay.hpp: the way back, the vote, the seats that are missing, the countdown, and today's waiting, lag and out-of-sync lines): remake UI, the original has
// no such text. What the network layer says is looked at here, the rules and the words are the model's.
NetOverlayLine Application::net_overlay_now() const { return net_overlay_line(net_overlay_input()); }

NetOverlayInput Application::net_overlay_input() const {
    NetOverlayInput in;
    if (!network_active() || net_->phase() != net::NetGame::Phase::Playing) return in;
    in.desynced = net_->desynced();
    in.electing = net_->electing();
    in.stalled_ms = net_->stalled_ms();
    const uint8_t slow = net_->laggard();
    if (slow < 4) in.waiting_for = sim_.get_player_name(slow);
    in.catching_up = net_->catching_up();
    if (const std::optional<uint32_t> self_lag = net_->self_lag_behind_ms()) in.self_lag_behind_ms = *self_lag;
    if (const std::optional<net::NetGame::LagNotice> lag = net_->lag_notice()) {
        in.lag_seat = lag->seat;
        in.lag_name = sim_.get_player_name(lag->seat);
        in.lag_behind_ms = lag->behind_ms;
    }
    in.notice = net_->match_notice();                                   // "Bob is the host now." for a few seconds
    // the way back and the held match
    const net::PauseInfo pause = net_->pause_info();
    in.reconnecting = pause.reconnecting;
    in.away_s = pause.away_s;
    in.attempts = pause.attempts;
    in.way_back_catching_up = pause.catching_up;
    in.held_ms = held_since_ms_ >= 0.0 ? static_cast<uint32_t>(std::max(0.0, net_time_ms_ - held_since_ms_)) : 0u;
    for (const net::PauseInfo::Seat& seat : pause.missing) in.missing.push_back(NetOverlaySeat{seat.seat, seat.name, seat.away_s, seat.catching_up, seat.progress});
    in.pause_left_s = pause.pause_left_s;
    in.bot_vote = pause.bot_vote;
    if (pause.difficulty_supported) in.difficulty = static_cast<unsigned>(vote_level_);
    in.replacements = replacements_;
    in.no_bot_votes = pause.no_bot_votes;
    if (pause.vote_open) {
        in.wait_key = hotkeys_.formatted(HotkeyAction::VoteWait);
        in.continue_key = hotkeys_.formatted(HotkeyAction::VoteContinue);
    }
    in.vote_open = pause.vote_open;
    in.vote_seat = pause.vote_seat;
    in.vote_name = pause.vote_name;
    in.votes_continue = pause.votes_continue;
    in.voters = pause.voters;
    in.my_vote = pause.my_vote == net::PauseInfo::Choice::NoBot ? NetOverlayInput::Choice::NoBot
                 : pause.my_vote == net::PauseInfo::Choice::KeepWaiting ? NetOverlayInput::Choice::KeepWaiting
                 : pause.my_vote == net::PauseInfo::Choice::Continue  ? NetOverlayInput::Choice::Continue
                                                                       : NetOverlayInput::Choice::None;
    in.resume_seconds_left = pause.resume_seconds_left;
    in.back_name = back_name_;
    in.max_width = net_overlay_max_width(layout_.view());               // (a name that does not fit is cut: every line and every label fits the overlay at either picture)
    if (renderer_) in.measure = [this](const std::string& text) { return renderer_->get_text_width(text, FontSize::Px14); };
    return in;
}

NetOverlayMetrics Application::net_overlay_metrics(const NetOverlayLine& line) const {
    NetOverlayMetrics m;
    m.modal = line.modal;
    if (!renderer_) return m;
    for (const std::string& text : line.lines) m.line_w.push_back(renderer_->get_text_width(text, FontSize::Px14));
    m.text_h = renderer_->get_text_height(FontSize::Px14);
    if (line.vote.open) {
        m.difficulty = line.vote.difficulty != 0;
        m.count_w = renderer_->get_text_width(line.vote.count, FontSize::Px14);
        m.keep_w = renderer_->get_text_width(line.vote.keep, FontSize::Px14);
        if (!line.vote.no_bot.empty()) m.no_bot_w = renderer_->get_text_width(line.vote.no_bot, FontSize::Px14);
        m.go_on_w = renderer_->get_text_width(line.vote.go_on, FontSize::Px14);
    }
    return m;
}

NetOverlayLayout Application::overlay_layout(const NetOverlayLine& line) const {
    const LayoutRect area = line.modal ? LayoutRect{0, 0, picture_.w, picture_.h} : layout_.view();
    return net_overlay_layout(area, net_overlay_metrics(line), line.vote.open);
}

// The vote block's keys (default F2 keep waiting, F3 continue without player; customizable via HotkeyMap).
bool Application::handle_vote_key(const SDL_KeyboardEvent& key) {
    const bool is_wait = hotkeys_.matches(HotkeyAction::VoteWait, static_cast<int32_t>(key.key), key.mod);
    const bool is_cont = !is_wait && hotkeys_.matches(HotkeyAction::VoteContinue, static_cast<int32_t>(key.key), key.mod);
    if (!is_wait && !is_cont) return false;
    if (state_ != AppState::Playing || scorecard_.is_open() || !network_active()) return false;
    if (hud_.is_modal_open() && !hud_.is_match_start_modal_active()) return false;               // a dialog takes every key
    if (!net_->pause_info().vote_open) return false;
    const bool unmodified_printable = (key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) == 0 &&
                                      key.key >= 32 && key.key <= 126;
    if (unmodified_printable && hud_.chat_takes_text()) return false;
    if (key.repeat == 0) net_->vote(is_wait, false, vote_level_);
    return true;
}

// The vote block's buttons are the button class of the original's screens: the press captures, the release inside the same button is the choice, and what the button took never reaches the map
bool Application::handle_vote_mouse(const SDL_MouseButtonEvent& button) {
    if (state_ != AppState::Playing || scorecard_.is_open() || !network_active()) return false;
    const bool down = button.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    const int32_t bx = static_cast<int32_t>(button.x);
    const int32_t by = static_cast<int32_t>(button.y);
    if (hud_.is_modal_open() || game_menu_open_) {
        if (!down && button.button == SDL_BUTTON_LEFT && vote_press_.captured) {
            vote_press_ = {};
            return true;
        }
        return false;
    }
    if (button.button != SDL_BUTTON_LEFT) {
        if (!disconnect_modal_) return false;
        if (button.button == SDL_BUTTON_MIDDLE) disconnect_dragging_ = false;
        if (down) {
            SDL_KeyboardEvent key{};
            key.key = static_cast<SDL_Keycode>(hotkey_keycode_for_mouse_button(button.button));
            key.mod = static_cast<SDL_Keymod>(SDL_GetModState());
            if (key.key != 0 && handle_vote_key(key)) return true;
            if (key.key != 0 && hotkeys_.matches(HotkeyAction::QuitDialog, static_cast<int32_t>(key.key), key.mod)) {
                hud_.open_quit_dialog();
            } else if (button.button == SDL_BUTTON_MIDDLE && hud_.over_map(bx, by)) {
                disconnect_dragging_ = !overlay_layout(net_overlay_now()).panel.contains(bx, by);
            }
        }
        return true;
    }
    if (!disconnect_modal_ && !vote_press_.captured && !net_->pause_info().vote_open) return false;
    const NetOverlayLine line = net_overlay_now();
    DisconnectAction choice{};
    const auto layout = overlay_layout(line);
    // Keep the release captured even when a minimap click moves the camera.
    if (down && line.modal && renderer_ && !layout.panel.contains(bx, by) && hud_.over_minimap(bx, by)) {
        hud_.pan_camera_to_minimap(renderer_->camera(), current_level_.width(), current_level_.height(), bx, by);
    }
    const bool consumed = vote_press_.pointer(layout, line.subject, down, bx, by, choice);
    const auto previous_level = vote_level_;
    if (choice == DisconnectAction::Easy) vote_level_ = net::FillLevel::Easy;
    if (choice == DisconnectAction::Medium) vote_level_ = net::FillLevel::Medium;
    if (choice == DisconnectAction::Hard) vote_level_ = net::FillLevel::Hard;
    if (vote_level_ != previous_level && line.vote.go_on_pressed) net_->vote(false, false, vote_level_);
    if (choice == DisconnectAction::NoBot) net_->vote(false, true);
    if (choice == DisconnectAction::Leave) hud_.open_quit_dialog();
    if (choice == DisconnectAction::Wait || choice == DisconnectAction::Continue) net_->vote(choice == DisconnectAction::Wait, false, vote_level_);
    return consumed;
}

Application::NetVoteButtons Application::net_vote_buttons() const {
    NetVoteButtons out;
    const NetOverlayLine line = net_overlay_now();
    const NetOverlayLayout where = overlay_layout(line);
    out.open = where.has_vote;
    out.leave = where.leave;
    out.keep = where.keep;
    out.go_on = where.go_on;
    out.no_bot = where.no_bot;
    out.levels = where.levels;
    return out;
}

// The catch-up screen (page_layout.hpp): the machine runs the match from the server's log without drawing it. A machine that starts the match again (NetGame's BadRequest fallback) has it from the
// moment the old session ends: the loading picture, never the match that was reset behind it.
bool Application::catch_up_screen_active() const {
    if (state_ != AppState::Playing || scorecard_.is_open()) return false;
    if (catch_up_forced_) return true;
    if (!network_active()) return false;
    switch (net_->phase()) {
        case net::NetGame::Phase::Playing: return net_->pause_info().catching_up;
        case net::NetGame::Phase::Connecting:
        case net::NetGame::Phase::Loading: return true;
        default: return false;
    }
}

int32_t Application::catch_up_percent() const {
    if (!network_active() || net_->phase() != net::NetGame::Phase::Playing) return 0;
    return net_->pause_info().catch_up_percent;
}

void Application::render_catch_up_screen() {
    renderer_->set_picture(canvas().page());                             // (the loading screen is the whole canvas, or the 960 x 540 page centred in a bigger one, whatever picture the match has)
    draw_catch_up_screen(*renderer_, assets_, wide_pages(), catch_up_percent());
    renderer_->set_picture(picture_);
    hud_.render_quit_dialog_alone(*renderer_, assets_);                  // (Esc asked: the dialog is the match's own, over this picture)
}

void Application::render_net_overlay() {
    if (replay_mode_) return;
    const NetOverlayLine line = net_overlay_now();
    if (line.lines.empty() && !line.vote.open) return;
    using ants::assets::ColorRGBA;
    const ColorRGBA white{255, 255, 255, 255};
    const ColorRGBA red{255, 90, 90, 255};
    const ColorRGBA shade{0, 0, 0, 170};                                // (the dark box that every line has)
    const NetOverlayLayout where = overlay_layout(line);
    if (line.modal) {
        if (hud_.is_modal_open() || game_menu_open_) return;
        const LayoutRect& panel = where.panel;
        const ColorRGBA amber{255, 200, 105, 255};
        renderer_->fill_rect(0, 0, picture_.w, picture_.h, {3, 9, 12, 160});
        renderer_->fill_rect(panel.x, panel.y, panel.w, panel.h, {17, 32, 34, 255});
        renderer_->draw_rect(panel.x, panel.y, panel.w, panel.h, {106, 146, 136, 255});
        renderer_->fill_rect(panel.x, panel.y, panel.w, 3, amber);
        const auto centered = [&](const std::string& text, int32_t y, FontSize font, ColorRGBA color) {
            renderer_->draw_text(text, panel.x + (panel.w - renderer_->get_text_width(text, font)) / 2, y, color, font);
        };
        centered(line.resuming ? "Match Resuming" : "Player Disconnected", panel.y + 12, FontSize::Px24, white);
        centered(line.countdown, panel.y + 42, FontSize::Px35, amber);
        centered(line.resuming ? "Seconds to resume" : "Pause time remaining", panel.y + 86, FontSize::Px14, white);
        const auto& leave = where.leave;
        const bool hover = leave.contains(mouse_screen_x_, mouse_screen_y_);
        renderer_->fill_rect(leave.x, leave.y, leave.w, leave.h, hover ? ColorRGBA{123, 54, 49, 255} : ColorRGBA{74, 39, 39, 255});
        renderer_->draw_rect(leave.x, leave.y, leave.w, leave.h, {210, 119, 105, 255});
        const std::string quit = hotkeys_.formatted(HotkeyAction::QuitDialog) + " Quit";
        renderer_->draw_text(quit, leave.x + (leave.w - renderer_->get_text_width(quit, FontSize::Px14)) / 2,
                             leave.y + (leave.h - renderer_->get_text_height(FontSize::Px14)) / 2, white, FontSize::Px14);
    }
    for (size_t i = 0; i < line.lines.size() && i < where.lines.size(); ++i) {
        renderer_->fill_rect(where.lines[i].box.x, where.lines[i].box.y, where.lines[i].box.w, where.lines[i].box.h, shade);
        renderer_->draw_text(line.lines[i], where.lines[i].text_x, where.lines[i].text_y, i == 0 && line.alarm ? red : white, FontSize::Px14);
    }
    if (!where.has_vote) return;
    renderer_->fill_rect(where.count.box.x, where.count.box.y, where.count.box.w, where.count.box.h, shade);
    renderer_->draw_text(line.vote.count, where.count.text_x, where.count.text_y, white, FontSize::Px14);
    // the two buttons: the choice that this player made is the one that is pressed (a lit face and a white edge); the other is dark
    const auto button = [&](const LayoutRect& rect, const std::string& label, int32_t text_x, bool pressed) {
        const bool hover = rect.contains(mouse_screen_x_, mouse_screen_y_);
        renderer_->fill_rect(rect.x, rect.y, rect.w, rect.h, pressed || hover ? ColorRGBA{52, 124, 102, 240} : ColorRGBA{24, 40, 36, 215});
        renderer_->draw_rect(rect.x, rect.y, rect.w, rect.h, pressed ? ColorRGBA{235, 245, 240, 255} : ColorRGBA{90, 130, 110, 255});
        renderer_->draw_text(label, text_x, rect.y + (rect.h - renderer_->get_text_height(FontSize::Px14)) / 2, white, FontSize::Px14);
    };
    if (line.vote.difficulty) {
        for (unsigned i = 0; i < where.levels.size(); ++i) {
            const auto& rect = where.levels[i];
            const std::string label = net::fill_bot_name(static_cast<net::FillLevel>(i + 1));
            const int32_t x = rect.x + (rect.w - renderer_->get_text_width(label, FontSize::Px14)) / 2;
            button(rect, label, x, line.vote.difficulty == i + 1);
        }
    }
    button(where.keep, line.vote.keep, where.keep_text_x, line.vote.keep_pressed);
    if (where.no_bot.w > 0) {
        const int32_t x = where.no_bot.x + (where.no_bot.w - renderer_->get_text_width(line.vote.no_bot, FontSize::Px14)) / 2;
        button(where.no_bot, line.vote.no_bot, x, line.vote.no_bot_pressed);
    }
    button(where.go_on, line.vote.go_on, where.go_on_text_x, line.vote.go_on_pressed);
}

// The seat that the room gave this machine (the waiting room's Room message, or the Welcome of a rejoin at its Start) is told once, and again when it changes
void Application::note_seat() {
    const net::NetGame::Phase phase = net_->phase();
    if (phase != net::NetGame::Phase::Room && phase != net::NetGame::Phase::Loading && phase != net::NetGame::Phase::Playing) return;
    const uint8_t seat = net_->my_seat();
    if (seat >= sim::MAX_PLAYERS || seat == seat_told_) return;
    seat_told_ = seat;
    if (on_seat_known_) on_seat_known_(seat);
}

// Every frame of a match of the network: how long the match has been held on this screen (the missing seats are shown after a second), and who came back (the countdown that follows a return
// names the seat: "Bob is back"). A seat that was catching up when the list of the missing emptied is back; one that was still absent was dropped by the vote or the
// cap, and nobody is named. This machine's own way back says nothing of the others: what was known of them is old.
void Application::track_net_state() {
    if (!net_ || !net_->active() || net_->phase() != net::NetGame::Phase::Playing) {
        held_since_ms_ = -1.0;
        disconnect_modal_ = false;
        prev_missing_.clear();
        back_name_.clear();
        return;
    }
    const net::PauseInfo p = net_->pause_info();
    const bool own_way_back = p.reconnecting || p.catching_up;
    if (p.catching_up) catch_up_backlog_ = true;                         // (the turns that it runs now are not heard: see post_tick)
    const bool held = !own_way_back && (!p.missing.empty() || p.resume_seconds_left > 0);
    if (!p.vote_open || vote_subject_ != p.vote_seat) {
        vote_subject_ = p.vote_open ? p.vote_seat : 255;
        vote_level_ = net::FillLevel::Medium;
    }
    if (!held) replacements_.clear();
    if (!own_way_back && p.takeovers != takeover_levels_) {
        const auto& start = net_->start_info();
        auto names = start.names;
        for (uint8_t seat = 0; seat < sim::MAX_PLAYERS; ++seat) {
            const auto level = p.takeovers.level[seat];
            if (level == net::FillLevel::None) continue;
            auto& name = names[seat];
            if (name.empty()) name = net::seat_color_word(seat);
            if (held && takeover_levels_.level[seat] == net::FillLevel::None)
                replacements_.push_back({name, net::fill_bot_name(level)});
            // Keep the badge visible even when the HUD truncates a long name.
            name = "(Bot) " + name;
        }
        takeover_levels_ = p.takeovers;
        apply_team_names(names, start.roster);
    }
    if (!held) held_since_ms_ = -1.0;
    else if (held_since_ms_ < 0.0) held_since_ms_ = net_time_ms_;
    // Use the same visibility decision as drawing and hit testing, including the blip delay.
    const bool modal = held && net_overlay_now().modal;
    if (!modal || !disconnect_modal_ || hud_.is_modal_open()) disconnect_dragging_ = false;
    if (modal && !disconnect_modal_) {
        hud_.cancel_press();
        cancel_touch();
    }
    if (!modal && disconnect_modal_) vote_press_.action = DisconnectAction::None;
    disconnect_modal_ = modal;
    if (own_way_back) {
        prev_missing_.clear();
        back_name_.clear();
        return;
    }
    if (!p.missing.empty()) {
        prev_missing_ = p.missing;
        back_name_.clear();
        return;
    }
    if (!prev_missing_.empty()) {
        size_t back = 0;
        std::string name;
        for (const net::PauseInfo::Seat& seat : prev_missing_) {
            if (!seat.catching_up) continue;
            ++back;
            name = seat.name.empty() ? "Player " + std::to_string(static_cast<unsigned>(seat.seat) + 1u) : seat.name;
        }
        back_name_ = back == 1 ? name : std::string();
        prev_missing_.clear();
    }
    if (p.resume_seconds_left == 0) back_name_.clear();                  // (the countdown is over, or there was none: a blip)
}

// What the browser measurement of the prediction reads as the delay of the player's orders (ants_probe 7; no corner shows it). With the prediction on it is what the click FEELS: from the frame that
// took the order to the frame that shows it (a dash until an order has been felt, and for ten seconds after the last one); the network's delay, the time until the CONFIRMED engine applies the order,
// is what it was before, and is what the player feels when the prediction is off
std::optional<uint32_t> Application::order_delay_ms() const {
    if (!network_active()) return std::nullopt;
    if (net_->predicting()) {
        if (felt_delay_.stale(frame_ms())) return std::nullopt;
        return felt_delay_.felt_ms();
    }
    return net_->command_delay_ms();
}

// The network's part of the corner (ants_app/latency_corner.hpp): "ping NN ms" while a room or a match of a network game is on screen and the setting Show ping is on. Off, a game of one
// machine, the loading and quick help screens, a connection that is being made, one that failed or is over draw nothing here (and the ping text that opens the list of connections is not there).
std::optional<int32_t> Application::latency_limit_now() const {
    if (!network_active() || !menu_settings_.show_ping) return std::nullopt;
    const CornerScreen screen = state_ == AppState::MapSelect ? CornerScreen::Setup
                                : state_ == AppState::Playing ? (scorecard_.is_open() ? CornerScreen::Results : CornerScreen::Match)
                                                              : CornerScreen::Other;
    return latency_left_limit(true, net_->phase(), screen, layout_);
}

void Application::render_latency_corner(int32_t version_x, int32_t text_y, const CornerPlate& plate, const std::optional<int32_t>& left_limit, bool in_the_fps_place) {
    if (replay_mode_ || !left_limit) return;
    const CornerScreen screen = state_ == AppState::MapSelect ? CornerScreen::Setup
                                : state_ == AppState::Playing ? (scorecard_.is_open() ? CornerScreen::Results : CornerScreen::Match)
                                                              : CornerScreen::Other;
    const std::optional<uint32_t> ping_ms = net_->ping_ms();
    if (in_the_fps_place) {                                                // (the frame rate is off: the readout stands where its number stood, right aligned at the corner's edge)
        const int32_t w = renderer_->get_text_width(ping_text(ping_ms), FontSize::Px12);
        last_latency_layout_ = LatencyCornerLayout{false, plate.right_edge - w, text_y};
        renderer_->draw_text(ping_text(ping_ms), last_latency_layout_->ping_x, text_y, ants::assets::ColorRGBA{255, 255, 255, 255}, FontSize::Px12);
    } else {
        last_latency_layout_ = latency_corner_layout(*renderer_, ping_ms, version_x, text_y, *left_limit, plate);
        draw_latency_corner(*renderer_, ping_ms, version_x, text_y, *left_limit, plate);
    }
    if (screen == CornerScreen::Match) {                                   // the ping text opens the list of connections (a few pixels of margin: a finger's tap)
        const int32_t w = renderer_->get_text_width(ping_text(ping_ms), FontSize::Px12);
        connections_hit_ = LayoutRect{last_latency_layout_->ping_x - 4, last_latency_layout_->ping_y - 4, w + 8, font_cell_height(FontSize::Px12) + 8};
    }
}

// Who plays the match and what each one's round trip to the server is, as the countdown card's rows hold it: the server's broadcast measure for every person including yourself (protocol 31), falling back to local ping_ms() only before the first broadcast arrives
std::array<CountdownSeat, 4> Application::connection_seats() const {
    std::array<CountdownSeat, 4> seats{};
    if (!network_active()) return seats;
    const net::StartMsg& start = net_->start_info();
    const std::optional<uint32_t> own = net_->ping_ms();
    for (uint8_t seat = 0; seat < sim::MAX_PLAYERS; ++seat) {
        seats[seat].plays = (start.roster & (1u << seat)) != 0;
        seats[seat].name = start.names[seat];
        seats[seat].computer = seats[seat].plays && ai::is_reserved_bot_name(start.names[seat]);
        seats[seat].shows_ping = seats[seat].plays && !seats[seat].computer;
        seats[seat].ping_ms = displayed_seat_ping_ms(net_->peer_rtt_ms(seat), seat == net_->my_seat(), own);
    }
    return seats;
}

// The list of connections (connections_overlay.hpp), over the map view of a match of a network game while it is open: a click on the corner's ping text opens and closes it
void Application::render_connections() {
    if (!connections_open_ || !renderer_ || !network_active() || state_ != AppState::Playing || scorecard_.is_open() || net_->phase() != net::NetGame::Phase::Playing) return;
    const std::vector<ConnectionRow> rows = connection_rows(connection_seats(), net_->my_seat());
    draw_connections(*renderer_, connections_layout(layout_.view(), rows.size()), rows);
}

bool Application::handle_connections_mouse(const SDL_MouseButtonEvent& button) {
    if (button.button != SDL_BUTTON_LEFT) return false;
    const bool there = network_active() && state_ == AppState::Playing && !scorecard_.is_open() && net_->phase() == net::NetGame::Phase::Playing && !hud_.is_modal_open() &&
                       connections_hit_.w > 0 && connections_hit_.contains(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
    if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        connections_press_ = there;
        return there;
    }
    if (!connections_press_) return false;
    connections_press_ = false;
    if (there) connections_open_ = !connections_open_;
    return true;                                                         // (the release of a press that this took is nobody else's)
}

// ---- Native Ants & Uncles Hub & LobbyDirectory lifecycle and sync --------------------------------------------------

bool Application::online_hub_active() const noexcept {
#if defined(__EMSCRIPTEN__)
    return false;
#else
    return menu_enabled_ && !config_.headless && use_ui_3d();
#endif
}

std::string Application::online_services_base_url() const {
    if (ants::RELEASE_BUILD) return "https://play.playants.org";
    const ServerAddress& srv = start_menu_.server();
    if (!srv.tcp) {
        const std::string derived = derive_map_server_url(server_url(srv));
        if (!derived.empty()) return derived;
    }
    if (!config_.map_server_url.empty()) return config_.map_server_url;
    if (srv.tcp && net::is_strict_dev_loopback(srv.host)) {
        return "http://127.0.0.1:8080";
    }
    return "https://play.playants.org";
}

void Application::start_online_services_if_needed() {
    if (!online_hub_active()) return;
    start_menu_.set_show_host_visibility(true);
    start_menu_3d_.set_online_hub_enabled(true);
    map_select_3d_.set_hub_enabled(true);
    online_lobbies_3d_.set_host_private(start_menu_.settings().host_visibility == HostVisibility::Private);
#if !defined(__EMSCRIPTEN__)
    if (!online_hub_started_) {
        const std::string base = online_services_base_url();
        if (!base.empty()) {
            const bool hub_ok = hub_client_.start(base);
            const bool dir_ok = lobby_directory_.start(base);
            if (hub_ok || dir_ok) {
                online_hub_started_ = true;
                last_hub_state_gen_ = 0u;
                last_hub_chat_gen_ = 0u;
                last_dir_gen_ = 0u;
                last_dir_loading_ = false;
                last_hub_error_key_.clear();
                last_hub_presence_ = HubPresence{"", "", -1, false};
            }
        }
    }
#endif
}

void Application::stop_online_services() {
#if !defined(__EMSCRIPTEN__)
    if (online_hub_started_) {
        hub_client_.stop();
        lobby_directory_.stop();
        online_hub_started_ = false;
    }
#endif
}

void Application::sync_hub_presence() {
#if !defined(__EMSCRIPTEN__)
    if (!online_hub_started_) return;
    auto original_solo_map = [](std::string_view file) -> std::string {
        if (!hub_is_valid_map_file(file)) return {};
        std::string up(file);
        for (char& ch : up) {
            if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - ('a' - 'A'));
        }
        if (up == "TINY.LVL" || up == "SMALL.LVL" || up == "MEDIUM.LVL" ||
            up == "GAUNTLET.LVL" || up == "TREASURE.LVL" || up == "ISLANDS.LVL") {
            return up;
        }
        return {};
    };
    HubPresence want{};
    if (state_ == AppState::Playing) {
        if (scorecard_.is_open() || tutorial_active()) {
            want.at = "look";
        } else if (replay_mode_) {
            if (replay_live_ && replay_file_ && !replay_file_->complete && !replay_file_->match_over) {
                want.at = "watch";
                want.is_public = true;
                if (hub_is_valid_map_file(replay_file_->head.map_name)) {
                    want.map = replay_file_->head.map_name;
                }
            } else {
                want.at = "look";
            }
        } else if (network_active()) {
            const auto phase = net_->phase();
            if (phase == net::NetGame::Phase::Playing || phase == net::NetGame::Phase::Loading) {
                const net::RoomMsg& room = net_->room();
                const bool pub = room.lobby() && room.is_public();
                want.at = "play";
                want.is_public = pub;
                if (pub) {
                    const std::string& start_map = net_->start_info().map_name;
                    const std::string candidate = !start_map.empty()
                        ? start_map
                        : std::filesystem::path(config_.default_map_path).filename().string();
                    if (hub_is_valid_map_file(candidate)) want.map = candidate;
                    int count = 0;
                    const uint8_t roster = net_->start_info().roster;
                    for (uint8_t s = 0u; s < sim::MAX_PLAYERS; ++s) {
                        if (((roster >> s) & 1u) != 0u) ++count;
                    }
                    want.players = count;
                    const std::string& code = !current_room_code_.empty()
                        ? current_room_code_
                        : net_->join_target().room;
                    want.slot = parse_room_slot(code);
                }
            } else {
                want.at = "look";
            }
        } else {
            want.at = "play";
            want.is_solo = true;
            want.map = original_solo_map(std::filesystem::path(config_.default_map_path).filename().string());
        }
    } else if (state_ == AppState::MapSelect && network_active()) {
        const auto phase = net_->phase();
        const std::string& code = !current_room_code_.empty()
            ? current_room_code_
            : net_->join_target().room;
        if (phase == net::NetGame::Phase::Room) {
            want = hub_presence_for_room(net_->room(), code, net_->my_seat());
        } else if (phase == net::NetGame::Phase::Loading) {
            const net::RoomMsg& room = net_->room();
            const bool pub = room.lobby() && room.is_public();
            want.at = "play";
            want.is_public = pub;
            if (pub) {
                const std::string& candidate = !net_->start_info().map_name.empty()
                    ? net_->start_info().map_name
                    : room.map_name;
                if (hub_is_valid_map_file(candidate)) want.map = candidate;
                want.slot = parse_room_slot(code);
            }
        } else {
            want.at = "look";
        }
    } else {
        want.at = "look";
    }
    if (want != last_hub_presence_) {
        last_hub_presence_ = want;
        hub_client_.send_presence(want);
    }
#endif
}

void Application::sync_online_services() {
#if !defined(__EMSCRIPTEN__)
    if (!online_hub_started_) return;
    const HubSnapshot hub = hub_client_.snapshot();
    const std::string origin_url = online_services_base_url();

    if (hub.state_generation != last_hub_state_gen_) {
        last_hub_state_gen_ = hub.state_generation;

        ui_3d::HubAccountView acct{};
        acct.signed_in = hub.account.signed_in;
        acct.verified = hub.account.signed_in;
        acct.is_mod = hub.account.is_mod;
        acct.display_name = hub.account.name;
        acct.handle = hub.account.name;
        acct.auth_origin = origin_url;
        acct.hub_connected = (hub.ws_status == HubWsStatus::Connected);
        acct.reconnect_attempt = hub.reconnect_attempt;
        if (hub.ws_status == HubWsStatus::Connected) {
            acct.connection_status = "Connected";
            acct.retry_in_ms = 0u;
        } else if (hub.ws_status == HubWsStatus::Connecting) {
            acct.connection_status = "Connecting...";
            acct.retry_in_ms = 0u;
        } else {
            acct.connection_status = "Offline \xC2\xB7 Reconnecting...";
            const uint64_t now_steady_ms = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count());
            if (hub.next_retry_steady_ms > now_steady_ms) {
                acct.retry_in_ms = static_cast<uint32_t>(std::min<uint64_t>(hub.next_retry_steady_ms - now_steady_ms, 60000u));
            } else {
                acct.retry_in_ms = 0u;
            }
        }
        acct.on_retry_reconnect = [this]() {
            hub_client_.reconnect_now();
            lobby_directory_.refresh_now();
        };

        std::vector<ui_3d::HubOnlinePlayerView> online_players;
        online_players.reserve(hub.players.size());
        for (const HubOnlinePlayer& p : hub.players) {
            ui_3d::HubOnlinePlayerView v{};
            v.name = p.name;
            v.platform = parse_hub_platform(p.platform);
            v.is_mod = p.is_mod;
            v.is_verified = true;
            if (p.at == "play") v.activity = "In Match";
            else if (p.at == "wait" && p.slot > 0) v.activity = "Lobby #" + std::to_string(p.slot);
            else if (p.at == "wait") v.activity = "In Room";
            else v.activity = "Browsing";
            online_players.push_back(std::move(v));
        }

        ui_3d::HubLoginModalState modal{};
        modal.auth_origin = origin_url;
        switch (hub.login.status) {
            case HubLoginStatus::Starting:
                modal.open = true;
                modal.stage = ui_3d::HubLoginStage::Starting;
                modal.status_text = "Starting Discord sign-in...";
                break;
            case HubLoginStatus::WaitingBrowser:
                modal.open = true;
                modal.stage = ui_3d::HubLoginStage::WaitingForBrowser;
                modal.status_text = hub.login.user_code.empty()
                    ? "Finish signing in with Discord in your browser."
                    : ("Finish signing in with Discord in your browser (code: " + hub.login.user_code + ").");
                break;
            case HubLoginStatus::Polling:
                modal.open = true;
                modal.stage = ui_3d::HubLoginStage::Finalizing;
                modal.status_text = hub.login.user_code.empty()
                    ? "Confirming Discord session..."
                    : ("Confirming Discord session (code: " + hub.login.user_code + ")...");
                break;
            case HubLoginStatus::Failed:
                modal.open = true;
                modal.stage = ui_3d::HubLoginStage::Error;
                modal.status_text = hub.login.error.empty() ? "Discord sign-in failed. Please try again." : hub.login.error;
                break;
            case HubLoginStatus::Idle:
            case HubLoginStatus::Completed:
            case HubLoginStatus::Cancelled:
                modal.open = false;
                modal.stage = ui_3d::HubLoginStage::Idle;
                break;
        }

        const uint32_t online_n = static_cast<uint32_t>(std::max(0, hub.online_count));
        start_menu_3d_.set_hub_account(acct);
        start_menu_3d_.set_hub_online_players(online_players);
        start_menu_3d_.set_hub_online_count(online_n);
        start_menu_3d_.set_hub_login_modal(modal);

        online_lobbies_3d_.set_hub_account(acct);
        online_lobbies_3d_.set_hub_online_players(online_players);
        online_lobbies_3d_.set_hub_online_count(online_n);
        online_lobbies_3d_.set_hub_login_modal(modal);

        map_select_3d_.set_hub_account(acct);
        map_select_3d_.set_hub_online_players(std::move(online_players));
        map_select_3d_.set_hub_online_count(online_n);
        map_select_3d_.set_hub_login_modal(modal);

        if (hub.account.signed_in && !hub.account.name.empty() && !network_active() && player_name_ != hub.account.name) {
            apply_player_name(hub.account.name);
        }
        if (hub.play_pass.valid() && hub.play_pass.pass != last_applied_play_pass_) {
            if (net_ && net_->active() && net_->phase() == net::NetGame::Phase::Room &&
                net_->room().lobby() && !net_->room().starting()) {
                // Only apply play.pass to an active match connection whose server origin matches the Hub that issued it.
                const std::string active_url = net_->join_target().url;
                const std::string active_origin = !active_url.empty() ? derive_map_server_url(active_url) : std::string();
                const bool tls_or_dev_lb = active_url.rfind("wss://", 0) == 0 ||
                    (!ants::RELEASE_BUILD && active_url.rfind("ws://", 0) == 0 && active_origin == hub.play_pass.origin);
                if (!active_origin.empty() && active_origin == hub.play_pass.origin && tls_or_dev_lb) {
                    last_applied_play_pass_ = hub.play_pass.pass;
                    net_->request_name(hub.play_pass.name, hub.play_pass.pass);
                }
            }
        }
        const std::string err_key = hub.last_error_code + "|" + hub.last_error;
        if (!hub.last_error_code.empty() && err_key != last_hub_error_key_) {
            last_hub_error_key_ = err_key;
            start_menu_3d_.note_hub_error(hub.last_error_code, 0u);
            online_lobbies_3d_.note_hub_error(hub.last_error_code, 0u);
            map_select_3d_.note_hub_error(hub.last_error_code, 0u);
        }
    }

    if (hub.chat_generation != last_hub_chat_gen_) {
        // One poll can include a welcome and subsequent live lines.
        const bool hydrated = hub.history_generation > last_hub_chat_gen_;
        const uint64_t baseline = hydrated ? hub.history_generation : last_hub_chat_gen_;
        const auto live_count = static_cast<uint32_t>(hub.chat_generation - baseline);
        last_hub_chat_gen_ = hub.chat_generation;
        std::vector<ui_3d::HubChatLineView> lines;
        lines.reserve(hub.lines.size());
        for (size_t i = 0u; i < hub.lines.size(); ++i) {
            const HubChatLine& src = hub.lines[i];
            ui_3d::HubChatLineView v{};
            v.id = std::to_string(i + 1u);
            v.timestamp = format_hhmm(src.ts_ms);
            v.sender = src.who;
            v.text = src.text;
            v.platform = parse_hub_platform(src.platform);
            v.is_mod = src.is_mod;
            v.is_verified = !src.is_system && !src.who.empty();
            v.is_system = src.is_system;
            lines.push_back(std::move(v));
        }
        start_menu_3d_.set_hub_messages(lines);
        online_lobbies_3d_.set_hub_messages(lines);
        if (hydrated) map_select_3d_.hub_chat().clear_unread();
        map_select_3d_.set_hub_messages(std::move(lines), live_count);
    }

    const LobbyDirectorySnapshot dir = lobby_directory_.snapshot();
    if (dir.generation != last_dir_gen_ || dir.loading != last_dir_loading_) {
        const bool is_new_poll = (dir.generation != last_dir_gen_);
        last_dir_gen_ = dir.generation;
        last_dir_loading_ = dir.loading;
        if (is_new_poll && dir.ok && dir.recovered_from_offline && hub.ws_status == HubWsStatus::Disconnected) {
            hub_client_.reconnect_now();
        }
        start_menu_3d_.set_open_lobby_count(static_cast<uint32_t>(std::max(0, dir.layout.open_public_count)));
        online_lobbies_3d_.set_directory(build_lobby_directory_view(dir, hub));
    }

    sync_hub_presence();
    sync_hub_room_colors(hub);
#endif
}

void Application::hub_action_send_chat(const std::string& text) {
#if defined(__EMSCRIPTEN__)
    (void)text;
#else
    if (!online_hub_started_) return;
    const HubChatSendResult res = hub_client_.send_chat(text);
    if (!res.queued) {
        const std::string code = (res.retry_after_ms > 0u)
            ? "rate"
            : (hub_client_.signed_in() ? "Hub is offline - reconnecting" : "login");
        start_menu_3d_.note_hub_error(code, res.retry_after_ms);
        online_lobbies_3d_.note_hub_error(code, res.retry_after_ms);
        map_select_3d_.note_hub_error(code, res.retry_after_ms);
    }
#endif
}

void Application::hub_action_sign_in() {
#if !defined(__EMSCRIPTEN__)
    if (online_hub_started_) hub_client_.start_discord_login();
#endif
}

void Application::hub_action_reopen_login() {
#if !defined(__EMSCRIPTEN__)
    if (online_hub_started_) hub_client_.reopen_login_browser();
#endif
}

void Application::hub_action_cancel_login() {
#if !defined(__EMSCRIPTEN__)
    if (online_hub_started_) hub_client_.cancel_discord_login();
#endif
}

void Application::hub_action_sign_out() {
#if !defined(__EMSCRIPTEN__)
    if (!online_hub_started_) return;
    hub_client_.logout();
    last_applied_play_pass_.clear();
#endif
}

std::string Application::effective_online_player_name(const std::string& fallback) const {
#if !defined(__EMSCRIPTEN__)
    if (online_hub_started_) {
        const HubPlayPass pp = hub_client_.play_pass();
        if (pp.valid()) return pp.name;
        const HubSnapshot snap = hub_client_.snapshot();
        if (snap.account.signed_in && !snap.account.name.empty()) return snap.account.name;
    }
#endif
    const std::string cleaned = clean_player_name(fallback);
    return cleaned.empty() ? std::string("Player") : cleaned;
}

std::string Application::effective_name_pass(const std::string& player_name, const ServerAddress& target) const {
    const bool target_is_tls = !target.tcp && target.tls;
    const bool target_is_dev_loopback = !ants::RELEASE_BUILD && !target.tcp && !target.tls && net::is_strict_dev_loopback(target.host);
#if !defined(__EMSCRIPTEN__)
    if (online_hub_started_ && (target_is_tls || target_is_dev_loopback)) {
        const HubPlayPass pp = hub_client_.play_pass();
        const std::string target_origin = derive_map_server_url(server_url(target));
        const std::string hub_origin = !pp.origin.empty() ? pp.origin : hub_client_.origin_url();
        if (pp.valid() && pp.name == player_name && !target_origin.empty() && target_origin == hub_origin) {
            return pp.pass;
        }
    }
#endif
    if ((target_is_tls || target_is_dev_loopback || (!ants::RELEASE_BUILD && target.tcp && net::is_loopback_host(target.host))) &&
        player_name == config_.player_name) {
        return config_.name_pass;
    }
    return std::string();
}

}  // namespace ants::app
