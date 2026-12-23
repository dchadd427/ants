// The desktop start menu in the application (start_menu.hpp is its model and its drawing): what it asks for, the connection to the game server that Join and Host
// make, the way into the original's screens, and the way back after a network game. The menu is part of a run only when ApplicationConfig::start_menu says so
// (parse_arguments: a native game started without a mode on the command line); every other run has none of this code on its path.

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <random>

#include "ants_app/application.hpp"
#include "ants_app/tactical_ping.hpp"
#include "ants_app/version.hpp"
#include "ants_sim/sim_engine.hpp"

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>
#endif

namespace ants::app {

namespace {

SeatChoice seat_choice_of_level(ai::Level level) noexcept {
    switch (level) {
        case ai::Level::Easy: return SeatChoice::Easy;
        case ai::Level::Hard: return SeatChoice::Hard;
        case ai::Level::Medium: break;
    }
    return SeatChoice::Medium;
}

std::string unreachable_text(const std::string& server) { return "Cannot reach " + server + ". Check the server's address and your connection."; }

// One rule for a server that says nothing: the lookup that never ends, a connection that is never made, and a server that accepts and never sends its Welcome all end in this line (after
// 20 seconds for the whole attempt, or the 10 that the room's Welcome may take, whichever comes first)
std::string no_answer_text(const std::string& server) { return "The server " + server + " did not answer. Check the server's address and your connection."; }

void sync_start_menu_3d_identity(const HubClient& hub, bool hub_started,
                                 const ApplicationConfig& cfg, ui_3d::StartMenu3D& menu_3d) {
#if !defined(__EMSCRIPTEN__)
    if (hub_started) {
        const HubPlayPass pp = hub.play_pass();
        if (pp.valid()) { menu_3d.set_signed_in_identity(true, pp.name); return; }
        const HubSnapshot snap = hub.snapshot();
        menu_3d.set_signed_in_identity(snap.account.signed_in && !snap.account.name.empty(), snap.account.name);
        return;
    }
#else
    (void)hub; (void)hub_started;
#endif
    if (!cfg.name_pass.empty() && !cfg.player_name.empty()) {
        const std::string cleaned = clean_player_name(cfg.player_name);
        menu_3d.set_signed_in_identity(!cleaned.empty(), cleaned);
    }
}

}  // anonymous namespace

// The menu's settings, server, clipboard and callbacks (init, when this run has a menu)
void Application::init_start_menu() {
    start_menu_.set_own_seat(config_.local_player_id < 4 ? config_.local_player_id : uint8_t{0});
    MenuSettings settings;
    settings.load(config_store_);
    // The name that the screen proposes: --name, else what was stored, else the name of a network game ("Player": a network game never sends the user and machine name by itself)
    if (!config_.player_name.empty()) settings.name = clean_player_name(config_.player_name);
    if (settings.name.empty()) settings.name = "Player";
    for (const ai::BotSpec& bot : config_.bots) {                    // --start-menu --bot 1:hard: the seats start as the command line says
        if (bot.seat < 4 && bot.kind == "standard") settings.seats[bot.seat] = seat_choice_of_level(bot.level);
    }
    if (config_.teams.set) {                                                                      // --start-menu --teams 0+1: the Teams choices start as the command line says (a choice counts when its panel offers it)
        settings.teams = config_.teams;
        settings.host_teams = config_.teams;
    }
    if (config_.fill_bots.any()) settings.host_fill = config_.fill_bots;                         // --start-menu --fill-bots none,easy,hard,hard: the Host panel's rows start as the command line says
    start_menu_.set_settings(settings);

    // The server: --server, else the stored `server`, else the public beta server
    ServerAddress server;
    std::string why;
    if (!config_.server.empty() && parse_server(config_.server, server, why) && is_server_allowed_in_build(server)) {
        // (a command line that did not parse or targeted loopback in a release build never gets here: parse_arguments refuses it)
    } else if (!settings.server.empty() && parse_server(settings.server, server, why)) {
        if (!is_server_allowed_in_build(server)) {
            std::cerr << "[Application] settings: local/loopback server '" << settings.server << "' is disabled in release builds. The default " << server_label(ServerAddress{}) << " is used." << std::endl;
            server = ServerAddress{};
        }
    } else {
        if (!settings.server.empty()) std::cerr << "[Application] settings: " << why << " The default " << server_label(ServerAddress{}) << " is used." << std::endl;
        server = ServerAddress{};
    }
    start_menu_.set_server(server);

    start_menu_.set_on_change([this](MenuSetting which) { start_menu_.settings().write(config_store_, which); });
    start_menu_.set_on_play_sfx([this](uint32_t sound_id) { play_ui_sound(sound_id); });
    std::function<std::string()> get = config_.clipboard_get;
    std::function<bool(const std::string&)> set = config_.clipboard_set;
    if (!get) {
        get = []() {
            char* text = SDL_GetClipboardText();
            std::string out = text != nullptr ? text : "";
            if (text != nullptr) SDL_free(text);
            return out;
        };
    }
    if (!set) set = [](const std::string& text) { return SDL_SetClipboardText(text.c_str()); };
    start_menu_.set_clipboard(get, set);
    map_select_3d_.set_clipboard_getter(get);
}

// The newest fresh key of the store that this menu can use: a server of host:port (the entries of the browser's way are a URL and are for its page). The offer is what the first panel shows
// ("Rejoin your match (CODE)"); pressing it joins exactly that room, seat and server with exactly that key (begin_menu_rejoin).
std::optional<RejoinOffer> Application::rejoin_offer() {
    if (!rejoin_store_) return std::nullopt;
    for (const RejoinEntry& e : rejoin_store_->entries()) {                 // (newest first)
        ServerAddress server;
        std::string why;
        if (!parse_server(e.server, server, why) || server_label(server) != e.server || !is_server_allowed_in_build(server)) continue;
        return RejoinOffer{e.room, e.seat, server};
    }
    return std::nullopt;
}

// Validates saved rejoin.txt entries asynchronously via POST /rejoin-check so finished matches never render a stale Rejoin button.
void Application::begin_start_menu_rejoin_check() {
    if (!rejoin_store_) {
        rejoin_checker_.cancel();
        start_menu_.set_rejoin(std::nullopt);
        return;
    }

    std::vector<RejoinProbeCandidate> candidates;
    for (const RejoinEntry& e : rejoin_store_->entries()) {                 // (newest first)
        ServerAddress server;
        std::string why;
        if (!parse_server(e.server, server, why) || server_label(server) != e.server || !is_server_allowed_in_build(server)) {
            continue;
        }
        RejoinProbeCandidate cand;
        cand.entry = e;
        cand.server = server;
        cand.has_http_url = derive_rejoin_check_base_url(server, config_.map_server_url, cand.base_url);
        candidates.push_back(std::move(cand));
        if (candidates.size() >= kMaxRejoinProbeCandidates) break;
    }

    if (candidates.empty()) {
        rejoin_checker_.cancel();
        start_menu_.set_rejoin(std::nullopt);
        return;
    }

    const bool has_custom_probe = static_cast<bool>(config_.rejoin_liveness_probe);
    const bool allow_http_probe =
#if defined(__EMSCRIPTEN__)
        false;
#else
        !config_.headless || config_.enable_rejoin_liveness_check_for_test;
#endif

    // Probe asynchronously when a test probe is injected or when running interactively against a server with an HTTP(S) /rejoin-check origin.
    // Raw LAN TCP servers without an HTTP origin (and default headless tests without a probe hook) show the local offer immediately.
    if (has_custom_probe || (allow_http_probe && candidates.front().has_http_url)) {
        start_menu_.set_rejoin(std::nullopt);
        rejoin_checker_.start_check(std::move(candidates), config_.rejoin_liveness_probe);
        return;
    }

    rejoin_checker_.cancel();
    start_menu_.set_rejoin(RejoinOffer{candidates.front().entry.room, candidates.front().entry.seat, candidates.front().server});
}

void Application::pump_rejoin_check() {
    RejoinCheckBatchResult done;
    if (!rejoin_checker_.take_completed(done)) return;

    if (rejoin_store_) {
        for (const net::RejoinKey& stale : done.stale_keys) {
            rejoin_store_->forget(stale);
        }
    }

    if (state_ != AppState::StartMenu || start_menu_.panel() != MenuPanel::Main) return;

    auto still_stored = [this](const std::optional<RejoinOffer>& offer) -> std::optional<RejoinOffer> {
        if (!offer || !rejoin_store_) return std::nullopt;
        if (!rejoin_store_->find(server_label(offer->server), offer->room, offer->seat)) return std::nullopt;
        return offer;
    };

    if (std::optional<RejoinOffer> live = still_stored(done.live_offer)) {
        start_menu_.set_rejoin(std::move(live));
    } else if (std::optional<RejoinOffer> fallback = still_stored(done.indeterminate_fallback)) {
        start_menu_.set_rejoin(std::move(fallback));
    } else {
        start_menu_.set_rejoin(std::nullopt);
    }
}

// The first panel of the menu: the state, the pointer replayed into it (the pointer is one global, as for every screen)
void Application::enter_start_menu(const std::string& notice) {
    state_ = AppState::StartMenu;
    opening_fly_in_.reset();
    scorecard_vignette_.reset();
    apply_match_fullscreen(false);
    update_mouse_grab();
    refresh_transition_cursor();
    begin_start_menu_rejoin_check();
    start_menu_.show_main(notice);
    if (use_ui_3d()) {
        sync_start_menu_3d_identity(hub_client_, online_hub_started_, config_, start_menu_3d_);
        start_menu_3d_.enter(start_menu_, !config_.headless);
        menu_backdrop_3d_.activate(menu_showcase_map_path(), ui_3d::MenuBackdrop3D::Mode::StartMenu);
        if (config_.start_sky_phase_given) {
            menu_backdrop_3d_.set_diurnal_phase(config_.start_sky_phase, true);
        }
        if (mouse_has_moved_ && !pointer_outside_) {
            start_menu_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h, start_menu_);
        }
        return;
    }
    if (mouse_has_moved_ && !pointer_outside_) start_menu_.on_mouse_move(mouse_screen_x_, mouse_screen_y_);
}

void Application::enter_online_lobbies(const std::string& notice) {
    config_.alone = false;
    state_ = AppState::OnlineLobbies;
    opening_fly_in_.reset();
    scorecard_vignette_.reset();
    apply_match_fullscreen(false);
    update_mouse_grab();
    update_picture();
    refresh_transition_cursor();
    online_lobbies_3d_.set_host_private(start_menu_.settings().host_visibility == HostVisibility::Private);
    online_lobbies_3d_.set_status_notice(notice);
    online_lobbies_3d_.enter(!config_.headless);
    menu_backdrop_3d_.activate(menu_showcase_map_path(), ui_3d::MenuBackdrop3D::Mode::OnlineLobbies);
#if !defined(__EMSCRIPTEN__)
    if (lobby_directory_.running()) lobby_directory_.refresh_now();
#endif
    if (mouse_has_moved_ && !pointer_outside_) {
        online_lobbies_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h);
    }
}

void Application::apply_online_lobbies_action(const ui_3d::OnlineLobbiesAction& act) {
    switch (act.kind) {
        case ui_3d::OnlineLobbiesActionKind::None:
            break;
        case ui_3d::OnlineLobbiesActionKind::Back:
            abort_menu_connection();
            enter_start_menu();
            break;
        case ui_3d::OnlineLobbiesActionKind::Refresh:
            online_lobbies_3d_.set_status_notice("Refreshing...");
#if !defined(__EMSCRIPTEN__)
            if (lobby_directory_.running()) lobby_directory_.refresh_now();
#endif
            break;
        case ui_3d::OnlineLobbiesActionKind::HostNextAvailable: {
            start_menu_.set_host_visibility(act.is_private ? HostVisibility::Private : HostVisibility::Public);
            const MenuSettings& s = start_menu_.settings();
            const std::string name = effective_online_player_name(start_menu_.name());
            begin_lobby_host(static_cast<int>(act.slot), act.is_private, s.host_map, 4, net::FillPlan{}, LocalTeams{}, name, act.text);
            break;
        }
        case ui_3d::OnlineLobbiesActionKind::JoinRoom:
        case ui_3d::OnlineLobbiesActionKind::JoinWithCode: {
            std::string clean_code;
            std::string why;
            if (!check_room_code(act.text, clean_code, why)) {
                online_lobbies_3d_.set_status_notice(why);
                break;
            }
            set_fill_bots(net::FillLevel::None);
            set_start_teams(LocalTeams{});
            const std::string name = effective_online_player_name(start_menu_.name());
            begin_lobby_join(clean_code, name);
            break;
        }
        case ui_3d::OnlineLobbiesActionKind::SendHubChat:
            hub_action_send_chat(act.text);
            break;
        case ui_3d::OnlineLobbiesActionKind::SignInWithDiscord:
            hub_action_sign_in();
            break;
        case ui_3d::OnlineLobbiesActionKind::SignOutDiscord:
            hub_action_sign_out();
            break;
        case ui_3d::OnlineLobbiesActionKind::ReopenDiscordLogin:
            hub_action_reopen_login();
            break;
        case ui_3d::OnlineLobbiesActionKind::CancelDiscordLogin:
            hub_action_cancel_login();
            break;
    }
}

void Application::handle_menu_event(const SDL_Event& event) {
    if (use_ui_3d()) {
        ui_3d::StartMenuAction act = ui_3d::StartMenuAction::None;
        switch (event.type) {
            case SDL_EVENT_MOUSE_MOTION:
                note_pointer(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
                start_menu_3d_.on_mouse_move(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y), picture_.w, picture_.h, start_menu_);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
                if (start_menu_3d_.on_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button,
                                                 picture_.w, picture_.h, start_menu_)) {
                    play_ui_sound(sim::SoundID::ButtonClick);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
                act = start_menu_3d_.on_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button,
                                                 picture_.w, picture_.h, start_menu_);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                start_menu_3d_.on_mouse_wheel(static_cast<int32_t>(event.wheel.y), mouse_screen_x_, mouse_screen_y_,
                                              picture_.w, picture_.h, start_menu_);
                break;
            case SDL_EVENT_KEY_DOWN:
                act = start_menu_3d_.on_key(event.key.key, static_cast<uint16_t>(event.key.mod),
                                            event.key.repeat != 0, start_menu_);
                break;
            case SDL_EVENT_TEXT_INPUT:
                start_menu_3d_.on_text(event.text.text, start_menu_);
                break;
            default:
                break;
        }
        switch (act) {
            case ui_3d::StartMenuAction::None:
                break;
            case ui_3d::StartMenuAction::EnterSingleMapSelect: {
                MenuRequest req{};
                req.type = MenuRequest::Type::Single;
                req.name = clean_player_name(start_menu_.name());
                menu_start_single(req);
                break;
            }
            case ui_3d::StartMenuAction::StartTutorial:
                start_tutorial();
                break;
            case ui_3d::StartMenuAction::OpenOnlineLobbies:
                enter_online_lobbies();
                break;
            case ui_3d::StartMenuAction::OpenOptions:
                open_start_menu_options();
                break;
            case ui_3d::StartMenuAction::Quit:
                quit();
                break;
            case ui_3d::StartMenuAction::SendHubChat:
                hub_action_send_chat(start_menu_3d_.take_pending_hub_chat());
                break;
            case ui_3d::StartMenuAction::SignInWithDiscord:
                hub_action_sign_in();
                break;
            case ui_3d::StartMenuAction::SignOutDiscord:
                hub_action_sign_out();
                break;
            case ui_3d::StartMenuAction::ReopenDiscordLogin:
                hub_action_reopen_login();
                break;
            case ui_3d::StartMenuAction::CancelDiscordLogin:
                hub_action_cancel_login();
                break;
        }
        return;
    }
    switch (event.type) {
        case SDL_EVENT_MOUSE_MOTION:
            note_pointer(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            start_menu_.on_mouse_move(static_cast<int32_t>(event.motion.x), static_cast<int32_t>(event.motion.y));
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            start_menu_.on_mouse_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));              // (every press is preceded by a move to the pointer, as the original's input does)
            start_menu_.on_mouse_down(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button);
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            note_pointer(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            start_menu_.on_mouse_move(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y));
            start_menu_.on_mouse_up(static_cast<int32_t>(event.button.x), static_cast<int32_t>(event.button.y), event.button.button);
            break;
        case SDL_EVENT_KEY_DOWN:
            start_menu_.on_key(event.key.key, static_cast<uint16_t>(event.key.mod), event.key.repeat != 0);
            break;
        case SDL_EVENT_TEXT_INPUT:
            start_menu_.on_text(event.text.text);
            break;
        case SDL_EVENT_TEXT_EDITING:                                                // an input method's composition in progress (SDL_StartTextInput is on for the whole run): it is not text yet, the
            break;                                                           // committed characters arrive as SDL_EVENT_TEXT_INPUT (printable ASCII goes into the field, the rest is refused with a line)
        default:
            break;
    }
}

// Once per frame (pump_network): the menu's clock, what it asked for, and the connection that its Join or Host started
void Application::update_start_menu(float dt) {
    pump_rejoin_check();
    if (state_ == AppState::StartMenu) {
        start_menu_.update(dt);
        if (use_ui_3d()) {
            sync_start_menu_3d_identity(hub_client_, online_hub_started_, config_, start_menu_3d_);
            start_menu_3d_.update(dt, start_menu_);
        }
        const MenuRequest request = start_menu_.take_request();
        if (request.type != MenuRequest::Type::None) process_menu_request(request);
    } else if (state_ == AppState::OnlineLobbies) {
        online_lobbies_3d_.update(dt);
    } else if (state_ != AppState::MapSelect || menu_conn_.stage == MenuConnection::Stage::None) {
        return;
    }
    if ((state_ == AppState::StartMenu || state_ == AppState::OnlineLobbies || state_ == AppState::MapSelect) &&
        menu_conn_.stage != MenuConnection::Stage::None) {
        menu_conn_.elapsed_ms += static_cast<double>(dt) * 1000.0;
        pump_menu_connection();
    }
}

void Application::process_menu_request(const MenuRequest& request) {
    switch (request.type) {
        case MenuRequest::Type::None:
            break;
        case MenuRequest::Type::Quit:
            quit();
            break;
        case MenuRequest::Type::OpenLobbies:
            enter_online_lobbies();
            break;
        case MenuRequest::Type::Single:
            menu_start_single(request);
            break;
        case MenuRequest::Type::Join: {
            set_fill_bots(net::FillLevel::None);                          // (a player who joins fills nothing: only the leader's START seats bots, and the room's choice is its host's)
            set_start_teams(LocalTeams{});                                // (and chooses no teams)
            const std::string name = online_hub_started_ ? effective_online_player_name(request.name) : request.name;
            begin_menu_connection(false, request.room, name, 0, 0);
            break;
        }
        case MenuRequest::Type::Host: {
            if (use_ui_3d()) {
                const MenuSettings& s = start_menu_.settings();
                const std::string name = online_hub_started_ ? effective_online_player_name(request.name) : request.name;
                begin_lobby_host(0, request.visibility == HostVisibility::Private, s.host_map, 4,
                                 net::FillPlan{}, LocalTeams{}, name);
                break;
            }
            set_fill_bots(request.fill);                                  // the Host panel's seat rows: this player leads the room it makes, and its START carries the levels
            set_start_teams(LocalTeams{});                                // (the Teams choice is not the START's: it is in the room's create block, below, and the room makes the teams every time)
            static std::random_device entropy;
            const std::function<uint32_t()> random = config_.room_code_random ? config_.room_code_random : std::function<uint32_t()>([]() { return static_cast<uint32_t>(entropy()); });
            const std::string code = make_room_code(random);              // (only a name: 6 random letters and numbers)
            const net::CreateBlock block = make_create_block(menu_map(static_cast<size_t>(request.map)), request.players, request.teams);
            begin_menu_connection(true, code, request.name, request.players, request.map, nullptr, nullptr, &block);
            break;
        }
        case MenuRequest::Type::Rejoin:
            set_fill_bots(net::FillLevel::None);                          // (a player who comes back to a match fills nothing)
            begin_menu_rejoin(request);
            break;
        case MenuRequest::Type::Cancel:
            abort_menu_connection();
            start_menu_.connection_cancelled();
            break;
        case MenuRequest::Type::LeaveRoom:
            abort_menu_connection();
            start_menu_.room_left();
            break;
        case MenuRequest::Type::EnterRoom:
            if (menu_conn_.stage == MenuConnection::Stage::InRoom && net_ && net_->phase() == net::NetGame::Phase::Room) {
                menu_conn_.stage = MenuConnection::Stage::None;
                show_opening_screens();                               // the quick help (when the option asks for it), then the room's screen: the leader's, with START
            }
            break;
    }
}

// ---- the connection --------------------------------------------------------------------------------------------------------------------------------

void Application::begin_lobby_host(int slot, bool is_private, int map_idx, int players,
                                   const net::FillPlan& fill, const LocalTeams& teams, const std::string& name,
                                   const std::string& room_title) {
    const bool from_lobbies = (state_ == AppState::OnlineLobbies);
    abort_menu_connection();
    set_fill_bots(fill);
    set_start_teams(LocalTeams{});
    const int start_slot = (slot > 0) ? slot : std::max(1, lobby_directory_.first_available_slot());
    const std::string code = room_code_for_slot(start_slot, is_private, config_.room_code_random);
    const std::string clean_title = net::sanitize_room_title(room_title);
    // Protocol 16/32 lobby rooms always declare 4 seats with kCreateLeaderStarts | kCreateLobby.
    net::CreateBlock block = make_create_block(menu_map(static_cast<size_t>(map_idx)), 4, teams, true);
    block.flags = static_cast<uint8_t>(block.flags | net::kCreateLobby);
    block.room_title = clean_title;

    menu_conn_ = MenuConnection{};
    menu_conn_.stage = MenuConnection::Stage::Lookup;
    menu_conn_.hosting = true;
    menu_conn_.lobby_bootstrap = true;
    menu_conn_.from_online_lobbies = from_lobbies;
    menu_conn_.want_public = !is_private;
    menu_conn_.host_slot = start_slot;
    menu_conn_.host_retries = 0;
    menu_conn_.room = code;
    menu_conn_.name = name;
    menu_conn_.server = start_menu_.server();
    menu_conn_.label = server_display(menu_conn_.server);
    menu_conn_.players = std::clamp(players, 2, 4);
    menu_conn_.map = map_idx;
    menu_conn_.create = block;
    menu_conn_.initial_fill = fill;
    menu_conn_.initial_teams = teams;
    menu_conn_.initial_title = clean_title;
    retarget_map_fetcher_for_server(menu_conn_.server);
    if (from_lobbies) {
        online_lobbies_3d_.set_status_notice("Creating Lobby #" + std::to_string(start_slot) + "...");
    }
    host_lookup_.start(menu_conn_.server.host, config_.host_resolver, config_.host_launcher);
}

void Application::begin_lobby_join(const std::string& room_code, const std::string& name) {
    const bool from_lobbies = (state_ == AppState::OnlineLobbies);
    begin_menu_connection(false, room_code, name, 0, 0);
    menu_conn_.from_online_lobbies = from_lobbies;
    if (from_lobbies) {
        online_lobbies_3d_.set_status_notice("Joining " + room_code + "...");
    }
}

bool Application::start_bootstrap_connect() {
    menu_conn_.bootstrap_net = std::make_unique<net::NetGame>(sim_);
    menu_conn_.bootstrap_net->set_client_kind(net::kClientPage);
    if (config_.net_platform != 0) menu_conn_.bootstrap_net->set_platform(config_.net_platform);
    if (menu_conn_.create) menu_conn_.bootstrap_net->set_create(*menu_conn_.create);
    if (!config_.net_extra_ca_pem.empty()) menu_conn_.bootstrap_net->set_extra_trusted_ca_pem(config_.net_extra_ca_pem);
    menu_conn_.bootstrap_net->set_name_pass(effective_name_pass(menu_conn_.name, menu_conn_.server));
    const bool ok = menu_conn_.server.tcp
        ? menu_conn_.bootstrap_net->join(menu_conn_.resolved_address, menu_conn_.server.port, menu_conn_.name,
                                         uint8_t{255}, menu_conn_.room)
        : menu_conn_.bootstrap_net->join_url(server_url(menu_conn_.server), menu_conn_.name, uint8_t{255},
                                             menu_conn_.room, std::string(), net::SeatKey{}, menu_conn_.resolved_address);
    if (!ok) {
        const std::string err = menu_conn_.bootstrap_net->join_refusal().empty()
            ? unreachable_text(menu_conn_.label)
            : menu_conn_.bootstrap_net->join_refusal();
        menu_connection_failed(err);
        return false;
    }
    menu_conn_.stage = MenuConnection::Stage::BootstrapJoining;
    return true;
}

bool Application::start_takeover_connect(uint8_t seat, const net::SeatKey& key) {
    net_ = std::make_unique<net::NetGame>(sim_);
    net_time_ms_ = 0.0;
    attach_net();
    net_->set_client_kind(net::kClientGame);
    if (config_.net_platform != 0) net_->set_platform(config_.net_platform);
    if (!config_.net_extra_ca_pem.empty()) net_->set_extra_trusted_ca_pem(config_.net_extra_ca_pem);
    net_->set_name_pass(effective_name_pass(menu_conn_.name, menu_conn_.server));
    const bool ok = menu_conn_.server.tcp
        ? net_->join(menu_conn_.resolved_address, menu_conn_.server.port, menu_conn_.name, seat,
                     menu_conn_.room, std::string(), key)
        : net_->join_url(server_url(menu_conn_.server), menu_conn_.name, seat, menu_conn_.room,
                         std::string(), key, menu_conn_.resolved_address);
    if (!ok) {
        const std::string err = net_->join_refusal().empty() ? unreachable_text(menu_conn_.label) : net_->join_refusal();
        menu_connection_failed(err);
        return false;
    }
    if (use_ui_3d()) net_->enable_lobby_handoff();
    menu_conn_.stage = MenuConnection::Stage::TakeoverJoining;
    return true;
}

void Application::send_initial_lobby_plan_and_visibility() {
    if (!net_ || !net_->active() || net_->phase() != net::NetGame::Phase::Room ||
        !net_->room().lobby() || !net_->is_leader()) {
        return;
    }
    const net::RoomMsg& room = net_->room();
    net::PlanMsg plan{};
    plan.map_name = !room.map_name.empty() ? room.map_name
                                           : (menu_conn_.create ? menu_conn_.create->map_name : std::string());
    for (size_t s = 0; s < sim::MAX_PLAYERS; ++s) {
        if (room.slots[s].state != net::SlotState::Empty) {
            plan.plan[s] = net::PlanKind::Open;
        } else {
            switch (menu_conn_.initial_fill.level[s]) {
                case net::FillLevel::Easy:   plan.plan[s] = net::PlanKind::Easy; break;
                case net::FillLevel::Medium: plan.plan[s] = net::PlanKind::Medium; break;
                case net::FillLevel::Hard:   plan.plan[s] = net::PlanKind::Hard; break;
                case net::FillLevel::None:   plan.plan[s] = net::PlanKind::Open; break;
            }
        }
    }
    plan.set_teams(menu_conn_.initial_teams);
    plan.mode = config_.game_mode;
    plan.explored_start = map_select_.explored_start();
    plan.fog = map_select_.is_fog_of_war_enabled();
    plan.room_title = menu_conn_.initial_title;
    net_->request_plan(plan);
    net_->request_visibility(menu_conn_.want_public);
    if (menu_conn_.want_public) last_public_refresh_ms_ = ants::app::sdl::ticks_ms();
}

// Join (hosting false: the room is the code that the player typed) and Host (hosting true: the code is a new random one, and the Hello carries the create block that the server makes the room from): the
// same path as `--join HOST:PORT --room CODE --name NAME [--room-map M --room-seats N]`, after the server's name has been looked up on a worker thread (the window stays alive; Esc cancels)
void Application::begin_menu_connection(bool hosting, const std::string& room, const std::string& name, int players, int map, const RejoinEntry* rejoin, const ServerAddress* server,
                                        const net::CreateBlock* create) {
    abort_menu_connection();
    menu_conn_ = MenuConnection{};
    menu_conn_.stage = MenuConnection::Stage::Lookup;
    menu_conn_.hosting = hosting;
    menu_conn_.lobby_bootstrap = use_ui_3d() && !hosting && !rejoin;
    menu_conn_.room = room;
    menu_conn_.name = name;
    menu_conn_.server = server != nullptr ? *server : start_menu_.server();
    menu_conn_.label = server_display(menu_conn_.server);
    menu_conn_.players = players;
    menu_conn_.map = map;
    if (create != nullptr) menu_conn_.create = *create;
    if (rejoin != nullptr) {
        menu_conn_.rejoin = true;
        menu_conn_.seat = rejoin->seat;
        menu_conn_.key = rejoin->key;
    }
    retarget_map_fetcher_for_server(menu_conn_.server);
    host_lookup_.start(menu_conn_.server.host, config_.host_resolver, config_.host_launcher);
}

// "Rejoin your match": the entry of the offer (its server, room and seat) is looked up again, since it may have been let go of or have grown too old while the menu stood open; then the same path as
// a Join, with the key in the Hello and the entry's seat asked for
void Application::begin_menu_rejoin(const MenuRequest& request) {
    const std::optional<RejoinEntry> kept = rejoin_store_ ? rejoin_store_->find(server_label(request.server), request.room, request.seat) : std::nullopt;
    if (!kept) {
        menu_connection_failed("There is no match to rejoin any more: its key was let go of, or it is too old.");
        return;
    }
    begin_menu_connection(false, request.room, request.name, 0, 0, &*kept, &request.server);
}

void Application::menu_connection_failed(const std::string& message) {
    const std::string text = message;
    const bool stay_on_lobbies = menu_conn_.from_online_lobbies || (state_ == AppState::OnlineLobbies);
    abort_menu_connection();
    if (stay_on_lobbies) {
        online_lobbies_3d_.set_status_notice(text);
        return;
    }
    if (state_ == AppState::MapSelect && !menu_enabled_) {
        show_setup_notice(text);
        return;
    }
    start_menu_.connection_failed(text);
    start_menu_.set_rejoin(rejoin_offer());                                  // (a refusal of a rejoin may have let go of the key: the first panel offers what is left)
}

// Nothing of an attempt stays: the lookup is given up, the connection is closed, the title is the program's again
void Application::abort_menu_connection() {
    host_lookup_.cancel();
    if (menu_conn_.bootstrap_net) {
        if (menu_conn_.stage == MenuConnection::Stage::BootstrapJoining) {
            menu_conn_.bootstrap_net->leave();
        }
        menu_conn_.bootstrap_net.reset();
    }
    if (net_) {
        net_->leave();
        net_.reset();
    }
    menu_conn_ = MenuConnection{};
    set_window_title(config_.title);
}

void Application::pump_menu_connection() {
    using Stage = MenuConnection::Stage;
    // The most the menu waits for a server that has not answered (a name that does not resolve, a connection that is neither made nor refused, a server that never says Welcome): the
    // player is told and may try again. (A player who is in the room already has nothing to wait for.)
    const bool waiting_connect = (menu_conn_.stage == Stage::Lookup || menu_conn_.stage == Stage::Joining ||
                                  menu_conn_.stage == Stage::BootstrapJoining || menu_conn_.stage == Stage::TakeoverJoining);
    if (waiting_connect && menu_conn_.elapsed_ms > static_cast<double>(config_.menu_connect_timeout_ms)) {
        menu_connection_failed(no_answer_text(menu_conn_.label));
        return;
    }
    switch (menu_conn_.stage) {
        case Stage::None:
            break;
        case Stage::Lookup: {
            if (menu_conn_.resolved_address.empty()) {
                const HostLookup::State state = host_lookup_.poll();
                if (state == HostLookup::State::Pending) break;
                if (state != HostLookup::State::Done) {
                    if (host_lookup_.start_failed()) menu_connection_failed("Could not start the lookup of " + menu_conn_.server.host + " (the system has no thread to spare). Please try again.");
                    else menu_connection_failed("Cannot find " + menu_conn_.server.host + ": the name is not known. Check the server's name and your connection.");
                    break;
                }
                menu_conn_.resolved_address = host_lookup_.address();
            }
            if (menu_conn_.lobby_bootstrap) {
                start_bootstrap_connect();
                break;
            }
            net_ = std::make_unique<net::NetGame>(sim_);
            net_time_ms_ = 0.0;
            attach_net();                                                    // (a guest announces nothing on the LAN: only a host's room does, so neither the announcement nor its version is set)
            if (config_.net_platform != 0) net_->set_platform(config_.net_platform);
            if (menu_conn_.create) net_->set_create(*menu_conn_.create);     // (the room that the server makes from this Hello when it has none of the code)
            if (!config_.net_extra_ca_pem.empty()) net_->set_extra_trusted_ca_pem(config_.net_extra_ca_pem);
            // An encrypted door (the default) joins by its wss URL with the address that the lookup gave; the certificate is checked for the name. A plain TCP server joins by that address.
            const uint8_t seat = menu_conn_.rejoin ? menu_conn_.seat : uint8_t{255};
            net_->set_name_pass(effective_name_pass(menu_conn_.name, menu_conn_.server));        // (protocol 29: verified Hub play pass when signed in, else --name-pass if matching --name)
            const bool joined = menu_conn_.server.tcp ? net_->join(menu_conn_.resolved_address, menu_conn_.server.port, menu_conn_.name, seat, menu_conn_.room, std::string(), menu_conn_.key)
                                                      : net_->join_url(server_url(menu_conn_.server), menu_conn_.name, seat, menu_conn_.room, std::string(), menu_conn_.key, menu_conn_.resolved_address);
            if (!joined) {
                // (no link could be made for the address: the same to the player as a server that does not answer; a refusal that has its own words, a plain link to the Internet or a TLS client that cannot start, says them)
                menu_connection_failed(net_->join_refusal().empty() ? unreachable_text(menu_conn_.label) : net_->join_refusal());
                break;
            }
            menu_conn_.stage = Stage::Joining;
            break;
        }
        case Stage::BootstrapJoining: {
            if (!menu_conn_.bootstrap_net) {
                // Delayed retry when returning to an existing lobby room whose match just ended.
                if (!menu_conn_.hosting && menu_conn_.host_retries > 0) {
                    if (menu_conn_.elapsed_ms >= static_cast<double>(menu_conn_.host_retries) * 700.0) {
                        start_bootstrap_connect();
                    }
                    break;
                }
                menu_connection_failed("The connection to " + menu_conn_.label + " failed.");
                break;
            }
            menu_conn_.bootstrap_net->update(static_cast<uint32_t>(menu_conn_.elapsed_ms));
            auto retry_next_slot = [&]() {
                if (menu_conn_.bootstrap_net) {
                    menu_conn_.bootstrap_net->leave();
                    menu_conn_.bootstrap_net.reset();
                }
                if (menu_conn_.host_retries >= 8) {
                    menu_connection_failed("Nearby lobby slots are busy right now. Please try again.");
                    return;
                }
                ++menu_conn_.host_retries;
                ++menu_conn_.host_slot;
                menu_conn_.room = room_code_for_slot(menu_conn_.host_slot, !menu_conn_.want_public, config_.room_code_random);
                if (menu_conn_.from_online_lobbies) {
                    online_lobbies_3d_.set_status_notice("Trying Lobby #" + std::to_string(menu_conn_.host_slot) + "...");
                }
                start_bootstrap_connect();
            };
            switch (menu_conn_.bootstrap_net->phase()) {
                case net::NetGame::Phase::Room: {
                    const bool created = menu_conn_.bootstrap_net->created();
                    if (menu_conn_.hosting && !created) {
                        retry_next_slot();
                        break;
                    }
                    // When returning to an existing room code (hosting == false), only push initial plan/visibility
                    // in TakeoverJoining if our Hello actually recreated the ended room.
                    menu_conn_.hosting = created;
                    // Stay on the ready-capable connection until the server announces START.
                    if (use_ui_3d() && !menu_conn_.bootstrap_net->is_leader()) {
                        net_ = std::move(menu_conn_.bootstrap_net);
                        net_time_ms_ = menu_conn_.elapsed_ms;
                        attach_net();
                        net_->enable_lobby_handoff();
                        menu_connected();
                        break;
                    }
                    // Hand over the lobby seat cleanly: keep bootstrap_net open until kClientGame takes over.
                    const uint8_t seat = menu_conn_.bootstrap_net->my_seat();
                    const net::SeatKey key = menu_conn_.bootstrap_net->seat_key();
                    start_takeover_connect(seat, key);
                    break;
                }
                case net::NetGame::Phase::Failed: {
                    const net::NetGame::FailReason fr = menu_conn_.bootstrap_net->fail_reason();
                    const net::RejectReason rr = menu_conn_.bootstrap_net->reject_reason();
                    if (!menu_conn_.hosting) {
                        // Plain rooms reject page clients. Retry the original game join once.
                        if (fr == net::NetGame::FailReason::Rejected && rr == net::RejectReason::BadRequest &&
                            !menu_conn_.create && !menu_conn_.fallback_legacy) {
                            menu_conn_.bootstrap_net.reset();
                            menu_conn_.fallback_legacy = true;
                            menu_conn_.lobby_bootstrap = false;
                            menu_conn_.stage = Stage::Lookup;
                            break;
                        }
                        if (fr == net::NetGame::FailReason::Rejected && rr == net::RejectReason::MatchRunning &&
                            menu_conn_.host_retries < 4) {
                            menu_conn_.bootstrap_net->leave();
                            menu_conn_.bootstrap_net.reset();
                            ++menu_conn_.host_retries;
                            const std::string wait_msg = "Waiting for room " + menu_conn_.room + " to reopen...";
                            if (menu_conn_.from_online_lobbies) {
                                online_lobbies_3d_.set_status_notice(wait_msg);
                            } else if (state_ == AppState::MapSelect) {
                                show_setup_notice(wait_msg);
                            }
                            break;
                        }
                        menu_connection_failed(menu_failure_text(menu_conn_.bootstrap_net.get()));
                        break;
                    }
                    if (fr == net::NetGame::FailReason::Rejected &&
                        (rr == net::RejectReason::Full || rr == net::RejectReason::MatchRunning)) {
                        retry_next_slot();
                        break;
                    }
                    if (fr == net::NetGame::FailReason::Rejected && rr == net::RejectReason::NoSuchRoom && !menu_conn_.fallback_legacy) {
                        // Legacy test server without lobby rooms (--demo-lobbies 0): fall back cleanly to plain room creation.
                        menu_conn_.bootstrap_net.reset();
                        menu_conn_.lobby_bootstrap = false;
                        menu_conn_.fallback_legacy = true;
                        static std::random_device entropy;
                        const std::function<uint32_t()> random = config_.room_code_random
                            ? config_.room_code_random
                            : std::function<uint32_t()>([]() { return static_cast<uint32_t>(entropy()); });
                        menu_conn_.room = make_room_code(random);
                        menu_conn_.create = make_create_block(menu_map(static_cast<size_t>(menu_conn_.map)), menu_conn_.players, menu_conn_.initial_teams);
                        net_ = std::make_unique<net::NetGame>(sim_);
                        net_time_ms_ = 0.0;
                        attach_net();
                        if (config_.net_platform != 0) net_->set_platform(config_.net_platform);
                        net_->set_create(*menu_conn_.create);
                        if (!config_.net_extra_ca_pem.empty()) net_->set_extra_trusted_ca_pem(config_.net_extra_ca_pem);
                        net_->set_name_pass(effective_name_pass(menu_conn_.name, menu_conn_.server));
                        const bool joined = menu_conn_.server.tcp
                            ? net_->join(menu_conn_.resolved_address, menu_conn_.server.port, menu_conn_.name, uint8_t{255}, menu_conn_.room)
                            : net_->join_url(server_url(menu_conn_.server), menu_conn_.name, uint8_t{255}, menu_conn_.room,
                                             std::string(), net::SeatKey{}, menu_conn_.resolved_address);
                        if (!joined) {
                            menu_connection_failed(net_->join_refusal().empty() ? unreachable_text(menu_conn_.label) : net_->join_refusal());
                            break;
                        }
                        menu_conn_.stage = Stage::Joining;
                        break;
                    }
                    menu_connection_failed(menu_failure_text(menu_conn_.bootstrap_net.get()));
                    break;
                }
                case net::NetGame::Phase::Connecting:
                    break;
                default:
                    menu_connection_failed("The connection to " + menu_conn_.label + " was lost before the lobby opened.");
                    break;
            }
            break;
        }
        case Stage::TakeoverJoining: {
            if (menu_conn_.bootstrap_net) {
                menu_conn_.bootstrap_net->update(static_cast<uint32_t>(menu_conn_.elapsed_ms));
            }
            if (!net_) {
                menu_connection_failed("The connection to " + menu_conn_.label + " failed.");
                break;
            }
            switch (net_->phase()) {
                case net::NetGame::Phase::Room: {
                    menu_conn_.bootstrap_net.reset();
                    if (menu_conn_.hosting) send_initial_lobby_plan_and_visibility();
                    current_room_code_ = menu_conn_.room;
                    apply_player_name(menu_conn_.name);
                    set_window_title((config_.title.empty() ? std::string("Ants") : config_.title) + " - room " + menu_conn_.room);
                    const bool has_custom_colors = std::any_of(
                        config_.custom_team_colors.begin(), config_.custom_team_colors.end(),
                        [](const auto& c) { return c.has_value(); });
                    if (has_custom_colors && net_->is_leader()) {
                        apply_custom_team_colors(config_.custom_team_colors, true);
                    }
                    menu_conn_.stage = MenuConnection::Stage::None;
                    show_opening_screens();
#if !defined(__EMSCRIPTEN__)
                    if (lobby_directory_.running()) lobby_directory_.refresh_now();
#endif
                    break;
                }
                case net::NetGame::Phase::Failed:
                    menu_connection_failed(menu_failure_text());
                    break;
                case net::NetGame::Phase::Connecting:
                    break;
                default:
                    menu_connection_failed("The connection to " + menu_conn_.label + " was lost during lobby handover.");
                    break;
            }
            break;
        }
        case Stage::Joining: {
            if (!net_) {
                menu_connection_failed("The connection to " + menu_conn_.label + " failed.");
                break;
            }
            switch (net_->phase()) {
                case net::NetGame::Phase::Room:
                    menu_connected();
                    break;
                case net::NetGame::Phase::Loading:                       // the last seat of a room: Welcome, Room and Start arrive together, the player is in the room and the match is loading
                case net::NetGame::Phase::Playing:
                    if (menu_conn_.rejoin) menu_rejoined();             // (a match that runs and gives this machine its seat: no waiting room, no quick help: the match begins by itself)
                    else menu_connected();
                    break;
                case net::NetGame::Phase::Failed:
                    menu_connection_failed(menu_failure_text());
                    break;
                case net::NetGame::Phase::Connecting:
                    break;                                                   // (the time limit above ends a wait that does not end)
                default:
                    menu_connection_failed("The connection to " + menu_conn_.label + " was lost before you were in the room.");
                    break;
            }
            break;
        }
        case Stage::InRoom: {
            if (!net_ || net_->phase() == net::NetGame::Phase::Failed || net_->phase() == net::NetGame::Phase::Over) {
                const std::string text = !net_ ? std::string("The connection to the server was lost.") : menu_failure_text();
                abort_menu_connection();
                start_menu_.room_left(text);
                break;
            }
            int players = 0;                                                 // the room as the server last said it: who is in
            for (const auto& slot : net_->room().slots) players += slot.state != net::SlotState::Empty ? 1 : 0;
            start_menu_.set_room_players(players, menu_conn_.players);
            break;
        }
    }
}

// The player is in the server's room (the first Room message arrived)
void Application::menu_connected() {
    if (menu_conn_.hosting && !net_->is_leader()) {
        // The server had a room with this code already (a one in ~890 million chance): the player joined somebody else's room instead of making one. Leave it.
        menu_connection_failed("That room code was taken already. Please try again.");
        return;
    }
    if (menu_conn_.hosting && !room_has_chosen_map()) {
        // The server makes a public room on the map that the create block names when it offers that map (--demo-maps), and on its default map when it does not: the player chose a map that this server does
        // not play. The room is left again, and the player is told which map it was.
        const MenuMap& wanted = menu_map(static_cast<size_t>(menu_conn_.map));
        menu_connection_failed(std::string("This server does not offer the ") + wanted.name + " map (its room is on " + net_->room().map_name + "). Choose another map.");
        return;
    }
    current_room_code_ = menu_conn_.room;
    if (!(!menu_conn_.hosting && menu_conn_.create.has_value())) {
        apply_custom_team_colors(CustomTeamColors{}, false);
    }
    apply_player_name(menu_conn_.name);
    set_window_title((config_.title.empty() ? std::string("Ants") : config_.title) + " - room " + menu_conn_.room);
    if (menu_conn_.hosting && !use_ui_3d()) {
        menu_conn_.stage = MenuConnection::Stage::InRoom;
        int players = 0;
        for (const auto& slot : net_->room().slots) players += slot.state != net::SlotState::Empty ? 1 : 0;
        start_menu_.show_room(menu_conn_.room, players, menu_conn_.players);
        return;
    }
    menu_conn_.stage = MenuConnection::Stage::None;
    show_opening_screens();                                                  // the quick help, then the room's screen: the guest's, or the leader's with START
}

// A rejoin is under way: the room has given this machine its seat and the match from the server's log (the net's events, StartRequested and Begun, take it from here: Application::net_begin_match)
void Application::menu_rejoined() {
    current_room_code_ = menu_conn_.room;
    apply_custom_team_colors(CustomTeamColors{}, false);
    apply_player_name(menu_conn_.name);
    set_window_title((config_.title.empty() ? std::string("Ants") : config_.title) + " - room " + menu_conn_.room);
    menu_conn_.stage = MenuConnection::Stage::None;
    menu_conn_.key = net::SeatKey{};                                         // (it is the net's now)
}

// The room that the server made is on the map that the menu asked for (the file's name without its extension is the map's word, in any case)
bool Application::room_has_chosen_map() const {
    if (!net_) return true;
    std::string stem = net_->room().map_name;
    const size_t dot = stem.rfind('.');
    if (dot != std::string::npos) stem.resize(dot);
    return stem.empty() || menu_map_index(stem) == menu_conn_.map;                       // (a room that names no map is the server's business)
}

// What a failed join says, in the menu's words: every reason the server can send (Reject) and every way the connection can fail before the room
std::string Application::menu_failure_text(const net::NetGame* source) const {
    const std::string& server = menu_conn_.label;
    const net::NetGame* ng = source != nullptr ? source : net_.get();
    if (!ng) return "The connection to " + server + " failed.";
    if (menu_conn_.rejoin && ng->fail_reason() == net::NetGame::FailReason::Rejected) return ng->status_text();      // the words of the way back (NetGame::way_back_text): the seat was dropped, the match is over, the server does not hold the seat ...
    switch (ng->fail_reason()) {
        case net::NetGame::FailReason::Unreachable: {
            const std::string cause = ng->link_failure_text();                  // (an encrypted link says why it was not made: a certificate that is not trusted, ...)
            return cause.empty() ? unreachable_text(server) : cause;
        }
        case net::NetGame::FailReason::NoAnswer:
            return no_answer_text(server);
        case net::NetGame::FailReason::Lost:
            return "The connection to " + server + " was lost before you were in the room. Please try again.";
        case net::NetGame::FailReason::Closed:
            return "The server closed the room.";
        case net::NetGame::FailReason::Rejected:
            switch (ng->reject_reason()) {
                case net::RejectReason::Full:
                    return "The room " + menu_conn_.room + " is full: all its seats are taken.";
                case net::RejectReason::VersionMismatch:
                    return "This game is " + std::string(VERSION_STRING) + ", but the server runs another version of the game. Update the game, or wait until the server is updated.";
                case net::RejectReason::MatchRunning:
                    return "The match in that room has already started. Ask for a new code.";
                case net::RejectReason::Kicked:
                    return "You were removed from the room.";
                case net::RejectReason::BadRequest:
                    return "The server did not accept the request. Check your name and the room code.";
                // (protocol 10: the answers to a Hello that shows a key. The menu's Hello never does, so a server does not send these to it; they are told in the words of the net layer's texts)
                case net::RejectReason::Dropped:
                    return "Sorry, you have been dropped from the game.";
                case net::RejectReason::RejoinFailed:
                    return "The game could not be rejoined.";
                case net::RejectReason::Superseded:
                    return "This game was taken over by another window.";
                case net::RejectReason::NoSuchRoom:
                    if (menu_conn_.hosting) return "The server could not make a room now: it is busy, or your network made many rooms. Try again in a minute.";
                    return "There is no room with the code " + menu_conn_.room + " on " + server + ". Check the code (capital letters matter).";
            }
            break;
        case net::NetGame::FailReason::None:
            break;
    }
    return "Could not join " + server + ": " + ng->status_text();
}

// ---- the way into the original's screens and the way back ----------------------------------------------------------------------------------

// Continue on the single-player panel: the match will have exactly the bots that `--bot SEAT:LEVEL` gives (same path: config_.bots, checked again at START with the fog option
// that the setup screen has then) and the teams that `--teams` gives (config_.teams); an empty list is the original's single-player game, unchanged. The name is the one of the panel's field
// (--name pre-fills it): the score box, the results, the chat and the setup screen show it, as for the name that a Join or a Host asks for.
void Application::menu_start_single(const MenuRequest& request) {
    config_.bots = request.bots;
    config_.teams = request.teams;
    if (use_ui_3d()) {
        config_.alone = config_.bots.empty();
    }
    apply_custom_team_colors(CustomTeamColors{}, false);
    const uint8_t own = local_player_id_ < 4 ? local_player_id_ : uint8_t{0};
    local_roster_ = (config_.bots.empty() && !game_for_one()) ? uint8_t{0x0F} : bot_roster(own);
    if (const std::string why = bot_setup_problem(own, false); !why.empty()) {
        std::cerr << "[Application] " << why << std::endl;
        start_menu_.show_main(why);
        return;
    }
    if (!request.name.empty()) local_player_name_ = request.name;           // the name in the panel's field is the player's in this game (the menu checked it as it checks Join's and Host's)
    apply_player_name(local_player_name_);
    apply_team_names(config_.bots.empty() ? config_.team_names : local_team_names(), uint8_t{0x0F});
    show_opening_screens();
}

// A network game is over, left or lost: nothing of it stays (the room, the match, the bots of a host, the results screen, the names of its players), and the player is at the menu again
void Application::return_to_start_menu(const std::string& notice_in, bool to_lobbies) {
    reset_potg_and_replay_watch();
    const std::string notice = notice_in;                                    // (a copy: the caller may pass net_notice_ or the status text of the net, which this function clears and destroys)
    if (net_) {
        net_end_session(std::string());                                      // (it stops the bots of the room)
        net_.reset();
    } else {
        stop_bots();
        finish_recording();
    }
    net_notice_.clear();
    config_.alone = false;
    set_fill_bots(net::FillPlan{});
    set_start_teams(LocalTeams{});
    current_room_code_.clear();
    apply_custom_team_colors(CustomTeamColors{}, false);
    last_public_refresh_ms_ = 0u;
    menu_conn_ = MenuConnection{};                                           // (a match that began while the room's code was on the screen left its attempt at InRoom; no lookup runs then)
    scorecard_.hide();
    hud_.close_quit_dialog();
    hud_.close_quick_help();
    hud_.release_input();
    hud_.set_menu_latched(false);
    if (menu_panel_) menu_panel_->close();
    game_menu_open_ = false;
    game_menu_closing_ = false;
    wheel_.reset();
    apply_player_name(local_player_name_);
    set_local_player(config_.local_player_id < 4 ? config_.local_player_id : uint8_t{0});      // (the HUD's init closes the quit dialog, the quick help and the options, and forgets the match's chat and selection)
    set_window_title(config_.title);
    if (to_lobbies) enter_online_lobbies(notice);
    else enter_start_menu(notice);
#if !defined(__EMSCRIPTEN__)
    if (lobby_directory_.running()) lobby_directory_.refresh_now();
#endif
    start_intro_music();
}

// Leave of a network game's screens (the setup screen's Leave, the results' Leave, the quit dialog's Yes): with a start menu the player is back at it, otherwise the program ends
void Application::leave_game() {
    if (menu_enabled_ && network_active()) {
        return_to_start_menu(std::string());
        return;
    }
    quit();
}

// The tick, chat and HUD hooks of a NetGame that the application owns (a room or a match)
void Application::attach_net() {
    hook_rejoin_store();
    net_->set_prediction_enabled(config_.prediction);                              // the prediction of the player's own orders (net::Prediction): on (the configuration's `prediction`: the tests set it)
    net_->set_on_prediction_dropped([this]() { hud_.set_sim_query(&sim_); });      // (its engine is gone: the HUD's special-target question goes back to the confirmed one at once)
    net_->set_fill_bots(config_.fill_bots);                                        // the bots that this machine's START seats in the empty seats (protocol 11; the menu's Host panel sets it)
    net_->set_start_teams(config_.teams);                                          // ... and the teams that it makes (protocol 13)
    net_->set_on_tick([this]() { post_tick(); });
    net_->set_on_executed([this](const net::TurnMsg& turn) {                       // every turn that the confirmed engine runs, the catch-up's too: the replay's recorder (docs/REPLAYS.md)
        if (recorder_) recorder_->on_turn(turn, sim_);
        live_stats_.on_turn(turn, sim_);
    });
    net_->set_on_wake([this]() { background_pump(); });                            // the browser build: a message of the server wakes a hidden page (docs/NETWORK_PORT.md)
    auto remote_ping_limiters = std::make_shared<std::array<PingRateLimiter, 4>>();
    auto local_ping_limiter = std::make_shared<PingRateLimiter>();
    net_->set_on_chat([this, remote_ping_limiters](const net::ChatMsg& m) {
        if (m.sender == net::kRoomSender && !m.team) {                            // the server's room itself speaks in the match ("Bot took over Ann (Green)": docs/BOT_TAKEOVER.md): the chat log and the status line
            hud_.receive_chat_message(m.sender, "Server", m.text, false, sim_.get_world_state());
            hud_.post_status(m.text);
            return;
        }
        if (m.sender == local_player_id_ || m.sender >= 4) return;                // the own text is in the log already
        if (m.team && is_ping_wire_message(m.text)) {
            PingKind kind = PingKind::Danger;
            int32_t tx = 0;
            int32_t ty = 0;
            if (!decode_ping(m.text, &kind, &tx, &ty)) return;
            if (!sim_.are_allies(m.sender, local_player_id_)) return;
            const int32_t gw = static_cast<int32_t>(sim_.grid().width());
            const int32_t gh = static_cast<int32_t>(sim_.grid().height());
            if (tx < 0 || ty < 0 || tx >= gw || ty >= gh) return;
            const uint64_t now_ms = static_cast<uint64_t>(SDL_GetTicks());
            if (!(*remote_ping_limiters)[m.sender].try_consume(now_ms)) return;
            const float wx = (static_cast<float>(tx) + 0.5f) * static_cast<float>(TILE_SIZE);
            const float wy = (static_cast<float>(ty) + 0.5f) * static_cast<float>(TILE_SIZE);
            hud_.add_tactical_ping(kind, m.sender, sim_.get_player_name(m.sender), wx, wy);
            audio_mixer_.play_sfx(ping_sound_id(kind), 0.75f, 200, false, 0);
            return;
        }
        hud_.receive_chat_message(m.sender, sim_.get_player_name(m.sender), m.text, m.team, sim_.get_world_state());
    });
    hud_.set_on_chat_send([this](const std::string& text, bool team) {
        if (network_active()) net_->chat(text, team);
    });
    hud_.set_ping_callback([this, local_ping_limiter](PingKind kind, float wx, float wy) {
        const uint64_t now_ms = static_cast<uint64_t>(SDL_GetTicks());
        uint64_t lockout_ms = 0u;
        if (!local_ping_limiter->try_consume(now_ms, &lockout_ms)) {
            hud_.post_status("Wait before pinging again.", true);
            return;
        }
        const int32_t gw = static_cast<int32_t>(std::max<uint32_t>(1u, sim_.grid().width()));
        const int32_t gh = static_cast<int32_t>(std::max<uint32_t>(1u, sim_.grid().height()));
        const int32_t tx = std::clamp(static_cast<int32_t>(wx) / TILE_SIZE, 0, gw - 1);
        const int32_t ty = std::clamp(static_cast<int32_t>(wy) / TILE_SIZE, 0, gh - 1);
        const float snapped_wx = (static_cast<float>(tx) + 0.5f) * static_cast<float>(TILE_SIZE);
        const float snapped_wy = (static_cast<float>(ty) + 0.5f) * static_cast<float>(TILE_SIZE);
        const uint8_t sender = local_player_id_ < 4 ? local_player_id_ : 0u;
        hud_.add_tactical_ping(kind, sender, sim_.get_player_name(sender), snapped_wx, snapped_wy);
        audio_mixer_.play_sfx(ping_sound_id(kind), 0.75f, 200, false, 0);
        on_tutorial_tactical_ping(kind, snapped_wx, snapped_wy);
        if (network_active()) {
            net_->chat(encode_ping(kind, tx, ty), true);
        }
    });
}

// Where the keys of the seats are kept: the browser's local storage (the web build), a file beside the settings file (the folder of --settings, else the per-user application folder), and memory
// alone for a run that has no settings file (a headless run: the tests'). rejoin_store.hpp
void Application::make_rejoin_store() {
#if defined(__EMSCRIPTEN__)
    static BrowserStorage storage;
    rejoin_store_ = std::make_unique<LocalStorageRejoinStore>(storage);
#else
    const std::string& settings = config_store_.location();
    if (settings.empty()) {
        rejoin_store_ = std::make_unique<MemoryRejoinStore>();
        return;
    }
    rejoin_store_ = std::make_unique<FileRejoinStore>((std::filesystem::path(settings).parent_path() / "rejoin.txt").string());
#endif
}

// The key of a seat is written when a server's room hands it out and let go of when it is of no more use (NetGame says when: the match ended, the seat was dropped, the player left ...). Nothing
// here ever prints it.
void Application::hook_rejoin_store() {
    if (!net_ || !rejoin_store_) return;
    net_->set_on_key([this](const net::RejoinKey& key) {
        if (rejoin_store_ && !rejoin_store_->put(key)) {
            std::cerr << "[Application] The key of your seat could not be kept: if this game is closed, it cannot take the seat back." << std::endl;
            return;
        }
#if defined(__EMSCRIPTEN__)
        const std::string map_name = net_ ? net_->room().map_name : std::string();
        EM_ASM(
            {
                try {
                    if (typeof window.antsRejoinKeySaved === "function") {
                        window.antsRejoinKeySaved(UTF8ToString($0), $1, UTF8ToString($2), UTF8ToString($3));
                    }
                } catch (e) {}
            },
            key.room.c_str(), static_cast<int>(key.seat), key.server.c_str(), map_name.c_str());
#endif
    });
    net_->set_on_forget_key([this](const net::RejoinKey& key) {
        if (rejoin_store_) rejoin_store_->forget(key);
#if defined(__EMSCRIPTEN__)
        EM_ASM(
            {
                try {
                    if (typeof window.antsRejoinKeyForgotten === "function") {
                        window.antsRejoinKeyForgotten(UTF8ToString($0), $1);
                    }
                } catch (e) {}
            },
            key.room.c_str(), static_cast<int>(key.seat));
#endif
    });
}

void Application::apply_player_name(const std::string& name) {
    player_name_ = name;
    map_select_.set_player_name(name);
    map_select_3d_.set_player_name(name);
    scorecard_.set_local_player_name(name);
    hud_.set_player_name(name);
}

void Application::set_window_title(const std::string& title) {
    window_title_ = title;
    if (window_ != nullptr) SDL_SetWindowTitle(window_, title.c_str());
}

// ---- the rest of a click that changed the screen ---------------------------------------------------------------------------------------------------

// Which screen is up, and which panel of the menu: a change of this value by a left press or release is a click that changed the screen. A request that the menu has taken but the
// application has not carried out yet (Continue, Cancel, Continue to the room, Quit) counts: its screen follows in the same frame.
uint32_t Application::screen_signature() const noexcept {
    return static_cast<uint32_t>(state_) | (static_cast<uint32_t>(start_menu_.panel()) << 8) | (start_menu_.has_request() ? 0x10000u : 0u);
}

void Application::begin_menu_gesture(uint32_t at_ms) {
    menu_gesture_pending_ = true;
    menu_gesture_ms_ = at_ms;
}

bool Application::swallow_menu_gesture(uint8_t clicks, uint32_t timestamp_ms) {
    if (!menu_gesture_pending_) return false;
    const bool within = static_cast<int32_t>(timestamp_ms - menu_gesture_ms_) <= static_cast<int32_t>(kDoubleClickMs);
    if (clicks > 1 || within) return true;
    menu_gesture_pending_ = false;                                           // a new click: it is the screen's
    return false;
}

std::string Application::menu_showcase_map_path() const {
    if (!config_.maps_dir.empty()) {
        std::error_code ec;
        const std::filesystem::path treasure = std::filesystem::path(config_.maps_dir) / MapSelectScreen::DEFAULT_MAP_FILE;
        if (std::filesystem::exists(treasure, ec) && std::filesystem::is_regular_file(treasure, ec)) {
            return treasure.string();
        }
    }
    return config_.default_map_path;
}

void Application::sync_map_select_3d_settings() {
    const uint8_t own = local_player_id_ < 4 ? local_player_id_ : uint8_t{0};
    map_select_3d_.set_local_seat(own);
    map_select_3d_.set_player_name(player_name_);
    map_select_3d_.set_fog_of_war(map_select_.is_fog_of_war_enabled(), map_select_.explored_start());
    map_select_3d_.set_game_mode(config_.game_mode);
    if (renderer_) map_select_3d_.set_lighting_preset(renderer_->lighting_preset_3d());
    map_select_3d_.set_seat_teams(network_active() ? net_->effective_teams().packed() : config_.teams.packed());
    map_select_3d_.set_custom_colors(config_.custom_team_colors);
    map_select_3d_.set_locked(map_select_.is_locked() || !pending_setup_map_name_.empty());

    std::array<SeatChoice, 4> seats{};
    if (network_active()) {
        for (size_t s = 0; s < 4; ++s) {
            switch (config_.fill_bots.level[s]) {
                case net::FillLevel::Easy:   seats[s] = SeatChoice::Easy; break;
                case net::FillLevel::Medium: seats[s] = SeatChoice::Medium; break;
                case net::FillLevel::Hard:   seats[s] = SeatChoice::Hard; break;
                case net::FillLevel::None:   seats[s] = SeatChoice::Empty; break;
            }
        }
    } else {
        for (const ai::BotSpec& b : config_.bots) {
            if (b.seat < 4 && b.seat != own) {
                seats[b.seat] = seat_choice_of_level(b.level);
            }
        }
    }
    map_select_3d_.set_seat_choices(seats);
    map_select_3d_.set_room_view(map_select_.room());
    if (network_active()) {
        std::array<net::SlotState, 4> slot_states{};
        if (net_->phase() == net::NetGame::Phase::Connecting || net_->phase() == net::NetGame::Phase::Failed) {
            if (own < 4) slot_states[own] = net_->is_host() ? net::SlotState::Host : net::SlotState::Client;
        } else {
            for (size_t s = 0; s < 4; ++s) slot_states[s] = net_->room().slots[s].state;
        }
        map_select_3d_.set_room_slot_states(slot_states);
    }
}

void Application::apply_map_select_3d_action(const ui_3d::MapSelect3DAction& act) {
    auto leads_lobby = [&]() -> bool {
        return net_ && net_->active() && net_->is_leader() && net_->room().lobby() && !net_->room().starting();
    };
    auto build_lobby_plan = [&]() -> net::PlanMsg {
        const net::RoomMsg& room = net_->room();
        net::PlanMsg plan{};
        plan.map_name = room.map_name;
        plan.plan = room.plan;
        plan.seat_teams = room.seat_teams;
        plan.mode = room.mode;
        plan.explored_start = room.explored_start;
        plan.fog = room.fog;
        plan.room_title = room.room_title;
        return plan;
    };
    switch (act.kind) {
        case ui_3d::MapSelect3DActionKind::None:
            break;
        case ui_3d::MapSelect3DActionKind::Back:
            if (menu_enabled_) {
                if (network_active()) return_to_start_menu(std::string(), menu_conn_.from_online_lobbies);
                else enter_start_menu(std::string());
            } else {
                leave_game();
            }
            break;
        case ui_3d::MapSelect3DActionKind::MapChanged: {
            pending_setup_map_name_.clear();
            map_select_3d_.set_notice(std::string());
            const auto& classic_maps = map_select_.get_maps();
            for (size_t i = 0; i < classic_maps.size(); ++i) {
                if (classic_maps[i].filename == act.text) {
                    map_select_.set_selected_index(static_cast<int32_t>(i));
                    break;
                }
            }
            const std::string local_path = map_select_3d_.selected_map_path();
            if (use_ui_3d() && !local_path.empty()) {
                menu_backdrop_3d_.select_map(local_path, ui_3d::MenuBackdrop3D::Mode::MapSelect);
            }
            if (net_ && net_->is_host()) {
                net_->set_map(act.text);
            } else if (leads_lobby()) {
                net::PlanMsg plan = build_lobby_plan();
                plan.map_name = act.text;
                net_->request_plan(plan);
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::FogChanged: {
            map_select_3d_.set_notice(std::string());
            map_select_.set_fog_of_war(act.flag, map_select_3d_.explored_start());
            if (net_ && net_->is_host()) {
                net_->set_fog(act.flag, map_select_3d_.explored_start());
                if (act.flag && !net_->room().fog) {
                    map_select_.set_fog_of_war(false);
                    map_select_3d_.set_fog_of_war(false);
                }
            } else if (leads_lobby()) {
                net::PlanMsg plan = build_lobby_plan();
                plan.explored_start = map_select_3d_.explored_start();
                plan.fog = act.flag;
                net_->request_plan(plan);
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::ModeChanged: {
            config_.game_mode = act.value;
            if (net_ && net_->is_host()) {
                net_->set_mode(act.value);
            } else if (leads_lobby()) {
                net::PlanMsg plan = build_lobby_plan();
                plan.mode = act.value;
                net_->request_plan(plan);
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::TeamsChanged: {
            map_select_3d_.set_notice(std::string());
            const LocalTeams teams = LocalTeams::from_seat_teams(act.value);
            if (leads_lobby()) {
                net::PlanMsg plan = build_lobby_plan();
                plan.seat_teams = teams.packed();
                net_->request_plan(plan);
            } else {
                set_start_teams(teams);
                map_select_3d_.set_seat_teams(teams.packed());
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::RoomTitleChanged: {
            if (leads_lobby()) {
                net::PlanMsg plan = build_lobby_plan();
                plan.room_title = net::sanitize_room_title(act.text);
                net_->request_plan(plan);
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::SeatPlanChanged: {
            map_select_3d_.set_notice(std::string());
            if (leads_lobby() && act.seat < sim::MAX_PLAYERS && act.value <= net::kPlanKindLast) {
                net::PlanMsg plan = build_lobby_plan();
                plan.plan[act.seat] = static_cast<net::PlanKind>(act.value);
                plan.seat_teams = map_select_3d_.seat_teams();
                net_->request_plan(plan);
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::VisibilityChanged: {
            if (leads_lobby()) {
                if (net_->request_visibility(act.flag) && act.flag) {
                    last_public_refresh_ms_ = ants::app::sdl::ticks_ms();
                }
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::KickSeat: {
            if (leads_lobby() && act.seat < sim::MAX_PLAYERS) {
                net_->request_remove(act.seat);
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::CopyRoomCode: {
            if (!act.text.empty()) {
                const bool copied = config_.clipboard_set ? config_.clipboard_set(act.text)
                                                          : (SDL_SetClipboardText(act.text.c_str()));
                if (copied) map_select_3d_.set_notice("Copied room code: " + act.text);
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::SendHubChat:
            hub_action_send_chat(act.text);
            break;
        case ui_3d::MapSelect3DActionKind::SignInWithDiscord:
            hub_action_sign_in();
            break;
        case ui_3d::MapSelect3DActionKind::SignOutDiscord:
            hub_action_sign_out();
            break;
        case ui_3d::MapSelect3DActionKind::ReopenDiscordLogin:
            hub_action_reopen_login();
            break;
        case ui_3d::MapSelect3DActionKind::CancelDiscordLogin:
            hub_action_cancel_login();
            break;
        case ui_3d::MapSelect3DActionKind::CustomColorsChanged:
            apply_custom_team_colors(map_select_3d_.custom_colors(), true);
            break;
        case ui_3d::MapSelect3DActionKind::LightingChanged:
            if (launch_sync_active() || map_select_.is_locked()) break;
            config_.lighting_preset = act.text;
            if (renderer_) renderer_->set_lighting_preset_3d(static_cast<render3d::LightingPreset>(act.value));
            break;
        case ui_3d::MapSelect3DActionKind::SeatBotChanged: {
            map_select_3d_.set_notice(std::string());
            const auto seats = map_select_3d_.seat_choices();
            if (network_active()) {
                net::FillPlan plan{};
                for (size_t s = 0; s < 4; ++s) {
                    switch (seats[s]) {
                        case SeatChoice::Easy:   plan.level[s] = net::FillLevel::Easy; break;
                        case SeatChoice::Medium: plan.level[s] = net::FillLevel::Medium; break;
                        case SeatChoice::Hard:   plan.level[s] = net::FillLevel::Hard; break;
                        case SeatChoice::Empty:  plan.level[s] = net::FillLevel::None; break;
                    }
                }
                set_fill_bots(plan);
                if (!net_->room().lobby()) set_start_teams(LocalTeams::from_seat_teams(map_select_3d_.seat_teams()));
            } else {
                const uint8_t own = local_player_id_ < 4 ? local_player_id_ : uint8_t{0};
                config_.bots.clear();
                for (uint8_t s = 0; s < 4; ++s) {
                    if (s == own || seats[s] == SeatChoice::Empty) continue;
                    ai::Level lvl = ai::Level::Medium;
                    if (seats[s] == SeatChoice::Easy) lvl = ai::Level::Easy;
                    else if (seats[s] == SeatChoice::Hard) lvl = ai::Level::Hard;
                    config_.bots.push_back(ai::BotSpec{s, "standard", lvl});
                }
                config_.alone = config_.bots.empty();
                local_roster_ = bot_roster(own);
                set_start_teams(LocalTeams::from_seat_teams(map_select_3d_.seat_teams()));
                apply_team_names(config_.bots.empty() ? config_.team_names : local_team_names(), uint8_t{0x0F});
            }
            break;
        }
        case ui_3d::MapSelect3DActionKind::MoveSeat: {
            map_select_3d_.set_notice(std::string());
            const uint8_t from = act.seat;
            const uint8_t to = act.value;
            if (from >= 4 || to >= 4 || from == to) break;
            if (network_active()) {
                if (net_move_seat(from, to)) swap_custom_team_colors(from, to, true);
                break;
            }
            if (from != local_player_id_) break;
            auto seats = map_select_3d_.seat_choices();
            seats[from] = SeatChoice::Empty;
            std::swap(seats[from], seats[to]);
            seats[to] = SeatChoice::Empty;
            local_player_id_ = to;
            config_.local_player_id = to;
            sim_.set_viewing_player_id(to);
            map_select_.set_player_team(to);
            map_select_3d_.set_local_seat(to);
            map_select_3d_.set_seat_choices(seats);
            if (renderer_) renderer_->set_hud_team(to);
            swap_custom_team_colors(from, to, false);
            if (config_.teams.any()) {
                config_.teams = LocalTeams::from_seat_teams(sim::swap_seat_teams(config_.teams.packed(), from, to));
                map_select_3d_.set_seat_teams(config_.teams.packed());
            }
            config_.bots.clear();
            for (uint8_t s = 0; s < 4; ++s) {
                if (s == to || seats[s] == SeatChoice::Empty) continue;
                ai::Level lvl = ai::Level::Medium;
                if (seats[s] == SeatChoice::Easy) lvl = ai::Level::Easy;
                else if (seats[s] == SeatChoice::Hard) lvl = ai::Level::Hard;
                config_.bots.push_back(ai::BotSpec{s, "standard", lvl});
            }
            config_.alone = config_.bots.empty();
            local_roster_ = bot_roster(to);
            apply_team_names(config_.bots.empty() ? config_.team_names : local_team_names(), uint8_t{0x0F});
            start_menu_.set_own_seat(to);
            break;
        }
        case ui_3d::MapSelect3DActionKind::SendChat:
            if (network_active()) {
                net_->chat(act.text);
            } else {
                map_select_3d_.append_local_chat(player_name_, act.text, local_player_id_, false);
            }
            break;
        case ui_3d::MapSelect3DActionKind::SetReady:
            if (!net_ || !net_->request_ready(act.flag)) play_effect(sim::SoundID::CantGo);
            break;
        case ui_3d::MapSelect3DActionKind::StartMatch:
            start_map_select_3d_match(act.text);
            break;
    }
}

}  // namespace ants::app
