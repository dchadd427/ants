// The start and the end of a match in the application (application.hpp): the map that loads, the computer players of a game on this computer and of a room, the teams, the way back to the setup screen.

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>

#include "ants_app/application.hpp"
#include "ants_app/version.hpp"
#include "ants_ai/bot.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_ai/bot_names.hpp"
#include "ants_ai/team_up.hpp"
#include "application_internal.hpp"

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>

// Whether this game is a frame of another page (the site's lobby page seats): it has no menu of its own, the page that holds it does
extern "C" {
EM_JS(int, ants_page_is_a_frame, (), {
    try { return window.top !== window ? 1 : 0; } catch (e) { return 1; }
});
}

// The tab goes to the front page, the site's menu: the address that the page's Menu button has too
extern "C" {
EM_JS(void, ants_go_to_front_page, (), {
    if (window.antsPlayerLeave && typeof window.antsPlayerLeave.disarm === 'function') window.antsPlayerLeave.disarm();
    window.location.assign('/');
});
// The match of a lobby room is over and the page holds this player's seat for the rematch (web/front/rematch.js, window.antsLeaveToRoom): it takes the tab back to the room and says so. 0: it does not (no such
// room, no results strip yet, a seat that is not kept, a storage that refuses), and the game goes to the front page.
EM_JS(int, ants_leave_to_room, (), {
    try { return typeof antsLeaveToRoom === "function" && antsLeaveToRoom() === true ? 1 : 0; } catch (e) { return 0; }
});
// The results' "Back to Ants & Uncles" (web/front/rematch.js, window.antsLeaveToHub): the page gives up the seat that it holds for the rematch and takes the tab to the front page. 0: the page has no such
// function (no room's page), and the game takes the tab to the front page itself.
EM_JS(int, ants_leave_to_hub, (), {
    try { return typeof antsLeaveToHub === "function" && antsLeaveToHub() === true ? 1 : 0; } catch (e) { return 0; }
});
}
#endif

namespace ants::app {

using namespace application_detail;

namespace {

// Where the commands of a game on this computer go, the HUD's orders and the computer players' alike: straight into the simulation, as a click of the local player does, and into the recording of the
// match when there is one (replay.hpp). The recording is told a command before the engine is given it, so that the command stands at the turn whose tick runs next.
class LocalSink final : public sim::CommandSink {
public:
    LocalSink(sim::SimulationEngine& sim, const std::unique_ptr<replay::Recorder>& recorder) : sim_(sim), recorder_(recorder) {}
    sim::CommandResult submit(const sim::Command& command) override {
        if (recorder_) recorder_->on_command(command);
        return sim_.apply_command(command);
    }

private:
    sim::SimulationEngine& sim_;
    const std::unique_ptr<replay::Recorder>& recorder_;     // (the application's: a match that ends or begins changes it, and the sink follows)
};

// ... and of a room's host: into the sequencer of the session, for the seat of the bot (the verdict arrives with the turn, like every command's: a bot ignores it)
class NetBotSink final : public sim::CommandSink {
public:
    NetBotSink(net::NetGame& net, uint8_t seat) : net_(net), seat_(seat) {}
    sim::CommandResult submit(const sim::Command& command) override {
        sim::CommandResult result;
        if (net_.submit_bot(seat_, command)) result.status = sim::CommandResult::Status::Applied;
        return result;
    }
    uint64_t applied_at(uint64_t now) const override { return net_.bot_apply_tick(now); }

private:
    net::NetGame& net_;
    uint8_t seat_;
};

constexpr uint8_t seat_bit(uint8_t seat) noexcept { return static_cast<uint8_t>(1u << seat); }

#if !defined(__EMSCRIPTEN__)
ServerAddress server_address_from_target(const net::JoinTarget& target, const ServerAddress& fallback) {
    ServerAddress srv = fallback;
    std::string why;
    if (!target.url.empty() && parse_server(target.url, srv, why)) {
        return srv;
    }
    if (!target.address.empty()) {
        const std::string spec = "tcp://" + target.address +
            (target.port != 0 ? (":" + std::to_string(target.port)) : std::string());
        if (parse_server(spec, srv, why)) {
            return srv;
        }
        srv = ServerAddress{};
        srv.host = target.address;
        srv.port = target.port != 0 ? target.port : kLocalServerPort;
        srv.tcp = true;
        srv.tls = false;
        srv.path.clear();
        return srv;
    }
    return fallback;
}
#endif

} // anonymous namespace

bool Application::start_game(const std::string& map_path) {
    stop_bots();
    uint8_t roster = 0x0F;
    if (!config_.bots.empty()) {                                      // a game with bots: re-checked at START (Fog of War is chosen on this screen)
        map_select_.set_room(MapSelectScreen::RoomView{});            // (a refusal of the last START is gone)
        const uint8_t own = local_player_id_ < 4 ? local_player_id_ : uint8_t{0};
        const std::string why = bot_setup_problem(own, map_select_.is_fog_of_war_enabled());
        if (!why.empty()) {
            show_setup_notice(why);
            return false;
        }
        roster = bot_roster(own);
        local_roster_ = roster;
    } else if (game_for_one()) {                                      // --alone: no other seat plays, so no other colony has a hill, ants or eggs
        roster = bot_roster(local_player_id_ < 4 ? local_player_id_ : uint8_t{0});
        local_roster_ = roster;
    }
    if (!load_match(map_path, config_.random_seed, roster, map_select_.is_fog_of_war_enabled(), config_.game_mode, map_select_.explored_start())) return false;
    apply_team_names(config_.bots.empty() ? config_.team_names : local_team_names(), roster);
    enter_match();
    if (config_.start_card_seconds > 0 && !network_active() && !replay_mode_) begin_local_countdown(roster, config_.start_card_seconds);
    const bool teams_made = form_start_teams();                       // --teams: the teams are made before the first tick (the dialog of the start is up)
    use_local_sink();
    begin_local_recording(config_.random_seed, teams_made);
    if (!config_.bots.empty()) start_local_bots(config_.random_seed);
    return true;
}

// The level, the simulation and the renderer of a match (the map file, the seed, the teams that play, the Fog of War option and the game mode are the whole
// shared state: every machine of a network match calls this with the same values).
bool Application::load_match(const std::string& map_path, uint32_t seed, uint8_t roster, bool fog, uint8_t game_mode, bool explored_start) {
    ants::assets::LevelValidation verdict;
    if (!current_level_.load_from_file(map_path, &verdict, ants::assets::LevelLimits::for_play_extended())) {
        std::cerr << "[Application] Failed to load level: " << map_path << std::endl;
        if (verdict.first_fatal()) std::cerr << "[Application]   " << verdict.reason() << std::endl;
        return false;
    }
    // Is the map playable by the teams of this match? (a start marker of a team that plays must lie inside the grid: the original has no behaviour for one outside)
    verdict = current_level_.validate(roster, ants::assets::LevelLimits::for_play_extended());
    if (!verdict.playable) {
        std::cerr << "[Application] The level cannot be played: " << map_path << std::endl;
        std::cerr << "[Application]   " << verdict.reason() << std::endl;
        return false;
    }
    config_.default_map_path = map_path;
    last_match_raw_level_ = current_level_;
    has_last_match_raw_level_ = true;
    reset_potg_and_replay_watch();
    if ((roster & 0x0Fu) != 0x0Fu) current_level_ = current_level_.for_roster(roster);      // no hill art for a team without a player

    sim_.set_fog_mode(network_active() ? sim::FogMode::Tactical3State : config_.fog_mode);
    sim_.set_observer_all_vision(false);
    sim_.set_explored_start(explored_start);
    sim_.set_fog_of_war_enabled(fog);
    sim_.set_game_mode(static_cast<sim::GameMode>(game_mode));               // (before init, like the fog: the rules of the match, the same on every machine; the Start decoder and parse_arguments let no other byte through)
    sim_.set_viewing_player_id(local_player_id_);
    sim_.init(current_level_, seed, roster);
    visual_fog_.begin(sim_);

    if (renderer_) {
        menu_backdrop_3d_.deactivate(renderer_.get(), nullptr);
        renderer_->set_level(current_level_);
        apply_match_zoom();                                                   // (the remembered level, or the nearest that this map offers)
        show_start_view();
    }
    uint8_t labelled = roster;                                                // the teams that get a score label
    if (!network_active() && !config_.label_unnamed_teams) {
        labelled = 0;
        for (uint8_t p = 0; p < 4; ++p) {
            if (((roster >> p) & 1u) != 0 && (p == local_player_id_ || !local_team_names()[p].empty())) labelled = static_cast<uint8_t>(labelled | (1u << p));
        }
    }
    hud_.set_roster_mask(labelled);
    scorecard_.set_shown_teams(labelled);                                     // the results list the same teams as the score labels
    return true;
}

// The moment a match starts for the player: music and the start sound, the HUD, the "get ready" modal, the Playing state.
void Application::enter_match(bool rejoin) {
    connections_open_ = false;                                       // (the list of connections is closed in a new match)
    connections_press_ = false;
    // In-Game Music: Shuffle between ANTS2A, ANTS2B, ANTSFUN3. A match that begins while the page is hidden (a background step) starts no music and no sound effect: the page
    // is not heard; the music starts when it is shown (apply_pending_music). A match that is rejoined is not announced: no start sound, no "Get ready" dialog below.
    const bool keep_replay_music = replay_mode_ && music_open_ && audio_mixer_.is_music_playing() &&
                                   audio_mixer_.music_filepath().find("INTRO") == std::string::npos;
    if (background_stepping_) {
        if (!keep_replay_music) pending_music_ = PendingMusic::InGame;
    } else {
        if (!keep_replay_music) play_next_ingame_music();
        // Play authentic random game startup sound (rndm1..6.wav / Sound IDs 7..12)
        if (!rejoin) play_startup_sound();
    }

    // Reset HUD & Scorecard
    hud_.set_game_mode(sim_.game_mode());
    hud_.init(local_player_id_, !rejoin);
    hud_.reset(!rejoin);
    if (!rejoin) hud_.start_match_modal(network_active());                  // (the simulation waits for it: update_simulation, post_tick)
    held_since_ms_ = -1.0;                                                  // (nothing of an earlier match's pauses and votes)
    catch_up_backlog_ = false;
    health_changes_.reset();                                                // (no damage or heal number of an earlier match)
    prev_missing_.clear();
    back_name_.clear();
    vote_press_ = {};
    disconnect_modal_ = false;
    cue_router_.reset();                                                    // (no cue of an earlier match is waited for)
    steal_score_sync_.reset();
    others_view_.forget();                                                  // (nor the world of both engines that an earlier match last showed: a new match never starts from it, whatever its stamp)
    felt_delay_ = net::FeltDelayMeter();
    orders_seen_ = 0;                                                       // (the match's own prediction counts its orders from none)
    prediction_cooldowns_reported_ = 0;
    tick_accumulator_ = 0.0f;                                               // the dialog and the match are counted from now
    start_dialog_clock_ms_ = 0.0;
    countdown_deadline_ms_ = -1.0;                                           // (net_begin_match starts the countdown card after this)
    local_countdown_ms_ = -1;                                                // (so does start_game, for a game on this computer)
    countdown_status_shown_ = -1;
    scorecard_.hide();
#if !defined(__EMSCRIPTEN__)
    if (on_back_to_room_ && on_back_to_hub_) {
        scorecard_.set_room_choice_labels("Back to Lobby", "");
    } else if (launched_from_external_lobby()) {
        scorecard_.set_room_choice_labels("Back to Lobby", "");
    } else if (menu_enabled_) {
        scorecard_.set_room_choice_labels("Back to Lobby", network_active() ? "" : "Main Menu");
    } else if (config_.start_in_map_select) {
        scorecard_.set_room_choice_labels("Back to Lobby", network_active() ? "" : "Leave Game");
    } else {
        scorecard_.set_room_choice_labels("Back to Lobby", "");
    }
#else
    scorecard_.set_room_choice_labels("Back to Lobby", "");
#endif
    match_over_handled_ = false;
    local_match_reported_ = network_active();                               // (a game on this computer tells the page at its first tick: once; a match of a room never does, also when it is left before the page is gone)
    state_ = AppState::Playing;
    update_picture();                                                       // (the match screen replaces whatever page was up)

    // Reset simulated cursor to middle of screen until actually seen moving
    mouse_screen_x_ = layout_.width / 2;
    mouse_screen_y_ = layout_.height / 2;
    mouse_has_moved_ = false;

    if (config_.select_ant_id > 0) {
        hud_.select_ant(static_cast<uint32_t>(config_.select_ant_id));
        if (renderer_) {
            for (const auto& a : sim_.get_world_state().ants) {
                if (a.id == static_cast<uint32_t>(config_.select_ant_id)) {
                    renderer_->camera().center_on(a.px, a.py, current_level_.width(), current_level_.height());
                    break;
                }
            }
        }
    } else if (config_.select_base_team >= 0) {
        hud_.select_base(config_.select_base_team);
    }

    state_ = AppState::Playing;
    match_started_ = true;
    scorecard_vignette_.reset();
    menu_backdrop_3d_.deactivate(renderer_.get(), &current_level_);
    // Ensure 3D full-bleed layout is active before computing opening camera fly-in target origin.
    if (renderer_) {
        const bool want_3d_hud = renderer_->is_view_3d_active() && !hud_3d::classic_hud_env_override();
        if (want_3d_hud != hud_.modern_3d_hud() || layout_.full_bleed != want_3d_hud) {
            layout_ = want_3d_hud
                ? ScreenLayout::full_bleed_size(layout_.width, layout_.height)
                : ScreenLayout::with_size(layout_.width, layout_.height);
            renderer_->set_layout(layout_);
            hud_.set_modern_3d_hud(want_3d_hud);
            hud_.set_layout(layout_);
            apply_match_zoom();
            show_start_view();
        }
    }
    const bool bypass_fly_in = !use_ui_3d() || rejoin || replay_mode_ || config_.headless ||
                               config_.select_ant_id > 0 || config_.select_base_team >= 0;
    begin_opening_fly_in(bypass_fly_in);
    apply_match_fullscreen(true);
    update_mouse_grab();
    refresh_transition_cursor();
}

// The names of the teams reach every place that shows one: the simulation's texts (alliances, drop-outs, the chat log), the HUD's score labels,
// the results rows and the local player's own label. An empty name keeps the color word.
void Application::apply_team_names(const std::array<std::string, 4>& names, uint8_t roster) {
    std::array<std::string, 4> all = names;
    if (!network_active() && local_player_id_ < 4) all[local_player_id_] = player_name_;      // a local game: the own name (--name) belongs to the own team
    for (uint8_t p = 0; p < 4; ++p) {
        sim_.set_player_name(p, ((roster >> p) & 1u) != 0 ? all[p] : std::string());       // an empty name is the color word again
    }
    hud_.set_team_names(all);
    scorecard_.set_player_names(all);
    if (local_player_id_ < 4 && !all[local_player_id_].empty()) {
        hud_.set_player_name(all[local_player_id_]);
        scorecard_.set_local_player_name(all[local_player_id_]);
    }
}

// ------------------------------------------------------------------------------------------------
// Computer players (docs/BOTS.md): the virtual clients of ants_ai. A game without --bot never gets here and runs no bot code.
// ------------------------------------------------------------------------------------------------

// "" when the game may start with the bots of the command line, else why it may not. `own_seat` is the person's seat (a room's host sits at seat 0).
std::string Application::bot_setup_problem(uint8_t own_seat, bool fog) const {
    if (config_.bots.empty()) return std::string();
    if (config_.net_role == ApplicationConfig::NetRole::Join) return "--bot cannot be used with --join: a guest never runs bots, the host's machine does.";
    ai::SetupInfo info;
    info.bots = config_.bots;
    info.fog = fog;
    info.human_mask = seat_bit(own_seat);
    info.roster = bot_roster(own_seat);
    return ai::check_setup(info);
}

bool Application::game_for_one() const {
    return config_.alone && config_.net_role == ApplicationConfig::NetRole::None;
}

uint8_t Application::bot_roster(uint8_t own_seat) const {
    uint8_t roster = seat_bit(own_seat);
    for (const ai::BotSpec& b : config_.bots) {
        if (b.seat < 4) roster = static_cast<uint8_t>(roster | seat_bit(b.seat));
    }
    return roster;
}

std::array<std::string, 4> Application::local_team_names() const {
    std::array<std::string, 4> names = config_.team_names;
    for (const ai::BotSpec& b : config_.bots) {
        if (b.seat < 4 && names[b.seat].empty()) names[b.seat] = ai::bot_display_name(b);      // a seat is shown as a bot; an explicit name wins
    }
    return names;
}

void Application::show_setup_notice(const std::string& text) {
    std::cerr << "[Application] " << text << std::endl;
    MapSelectScreen::RoomView view;                                   // the local setup screen: its prompt line is the status
    view.status = text;
    map_select_.set_room(view);
    map_select_3d_.set_notice(text);
}

// The bots of a local game, built after the simulation was initialised: their commands go straight into the simulation, like the local player's clicks
bool Application::start_local_bots(uint32_t match_seed) {
    stop_bots();
    if (config_.bots.empty() || network_active()) return false;
    bots_ = std::make_unique<ai::BotController>(sim_, match_seed);
    if (!config_.bot_trace_path.empty()) {
        auto sink = std::make_unique<ai::FileBotTraceSink>(config_.bot_trace_path);
        if (sink->ok()) {
            bot_trace_sink_ = std::move(sink);
            bots_->set_trace_sink(bot_trace_sink_.get());
        } else {
            std::cerr << "[Application] --bot-trace: " << sink->error() << std::endl;
        }
    }
    bool all = true;
    for (const ai::BotSpec& spec : config_.bots) {
        bot_sinks_.push_back(std::make_unique<LocalSink>(sim_, recorder_));
        std::string why;
        if (!bots_->add(spec, config_.make_local_bot(spec), *bot_sinks_.back(), why)) {
            std::cerr << "[Application] No bot at seat " << static_cast<unsigned>(spec.seat) << ": " << why << std::endl;
            all = false;
        }
    }
    return all;
}

// --teams: each pair of the plan becomes a team with the original's own commands, applied straight to the simulation before its first tick: the first seat invites, the second accepts (so the News Flash
// "... are a team now!" is in the chat log and no dialog opens). What cannot be made is said, and the game starts without teams.
bool Application::form_start_teams() {
    if (!config_.teams.any()) return false;                             // (a room never gets here: its machines make the teams of the Start message, net_load_match)
    const LocalTeamsPlan plan = plan_local_teams(config_.teams, sim_.roster_mask());
    if (!plan.why.empty()) {
        show_setup_notice("--teams " + local_teams_text(config_.teams) + ": " + plan.why + " The game starts without teams.");
        return false;
    }
    if (plan.pairs.empty()) return false;
    sim::apply_start_teams(sim_, config_.teams);
    return true;
}

// The HUD's orders of a game on this computer reach the engine through the sink that the recording sees too (a network game's reach net_, which hud_ is given when its match begins)
void Application::use_local_sink() {
    if (!local_sink_) local_sink_ = std::make_unique<LocalSink>(sim_, recorder_);
    hud_.set_command_sink(local_sink_.get());
}

// The recording of a match on this computer (replay.hpp), made when its engine has been initialised and its teams made, before any command is given. The engine says the seats that play and the Fog of War
// setting; the map is the one that load_match (or init) put in default_map_path. A match whose map a file cannot name is not recorded. The names are the ones that were typed or given: a bot's, --name,
// -N, a name typed in the start menu; what the program makes of the system user ("user@machine") stays out of a file that may be sent to somebody.
void Application::begin_local_recording(uint32_t seed, bool teams_made) {
    recorder_.reset();
    live_stats_.start(sim_);                                      // (the numbers of the results are counted from here whether the match can be recorded or not)
    withdraw_replay();
    replay::Header head;
    head.map_name = std::filesystem::path(config_.default_map_path).filename().string();
    if (!net::valid_map_name(head.map_name) || !net::hash_file(config_.default_map_path, head.map_hash)) return;
    head.venue = "local game";
    head.seed = seed;
    head.roster = sim_.roster_mask();
    head.explored_start = sim_.initial_layout() != nullptr;
    head.fog = sim_.is_fog_of_war_enabled();
    head.fog_mode = head.fog ? static_cast<uint8_t>(sim_.fog_mode()) : uint8_t{0};
    head.set_mode(static_cast<uint8_t>(sim_.game_mode()));        // (the rules the engine plays by: field 17 and the rules number of the file when it is not the original's game)
    std::array<std::string, 4> names = config_.bots.empty() ? config_.team_names : local_team_names();
    if (local_player_id_ < 4 && player_name_ != get_system_username()) names[local_player_id_] = player_name_;
    for (uint8_t p = 0; p < 4; ++p) head.names[p] = ((head.roster >> p) & 1u) != 0 ? names[p] : std::string();
    if (teams_made) {
        const LocalTeamsPlan plan = plan_local_teams(config_.teams, head.roster);
        head.teams = config_.teams.explicit_teams ? sim::StartTeams::from_seat_teams(sim::pack_start_teams_plan(plan)) : config_.teams;
    }
    head.recorder_seat = local_player_id_ < sim::MAX_PLAYERS ? local_player_id_ : replay::kNoSeat;
    head.lighting = renderer_ ? static_cast<uint8_t>(renderer_->lighting_preset_3d()) : uint8_t{0};
    head.custom_colors = team_colors::pack_wire_colors(config_.custom_team_colors);
    begin_recording(std::move(head));
}

// The host of a room runs the room's bots: their commands go into the host's sequencer. A guest (and a guest that took over as host) never does.
void Application::start_net_bots() {
    stop_bots();
    if ((config_.bots.empty() && fill_specs_.empty()) || !net_ || !net_->is_host()) return;
    const net::RoomMsg& room = net_->room();
    bots_ = std::make_unique<ai::BotController>(sim_, net_->start_info().seed);
    if (!config_.bot_trace_path.empty()) {
        auto sink = std::make_unique<ai::FileBotTraceSink>(config_.bot_trace_path);
        if (sink->ok()) {
            bot_trace_sink_ = std::move(sink);
            bots_->set_trace_sink(bot_trace_sink_.get());
        } else {
            std::cerr << "[Application] --bot-trace: " << sink->error() << std::endl;
        }
    }
    std::vector<ai::BotSpec> specs = config_.bots;                   // --bot's seats, and the seats that this machine's START filled
    specs.insert(specs.end(), fill_specs_.begin(), fill_specs_.end());
    for (const ai::BotSpec& spec : specs) {
        if (spec.seat >= 4 || room.slots[spec.seat].state != net::SlotState::Bot) continue;
        bot_sinks_.push_back(std::make_unique<NetBotSink>(*net_, spec.seat));
        std::string why;
        if (!add_bot(spec, *bot_sinks_.back(), why)) std::cerr << "[Application] No bot at seat " << static_cast<unsigned>(spec.seat) << ": " << why << std::endl;
    }
}

std::unique_ptr<ai::Bot> ApplicationConfig::make_local_bot(const ai::BotSpec& spec) const {
    if (bot_factory) return bot_factory(spec);
    if (local_commander && spec.kind == "standard")
        return std::make_unique<ai::CommanderBot>(spec.level, commander_style);
    return ai::make_bot(spec);
}

bool Application::add_bot(const ai::BotSpec& spec, sim::CommandSink& sink, std::string& why) {
    if (config_.bot_factory) return bots_->add(spec, config_.bot_factory(spec), sink, why);
    return bots_->add(spec, sink, why);
}

void Application::stop_bots() {
    bots_.reset();                                                    // (the controller first: it holds the sinks)
    bot_trace_sink_.reset();
    bot_sinks_.clear();
}

const ai::BotSpec* Application::bot_spec_of(uint8_t seat) const {
    for (const ai::BotSpec& b : config_.bots) {
        if (b.seat == seat) return &b;
    }
    return nullptr;
}

// A computer player holds the seat: in a local game the seats of the specs, in a room the slots that the room itself calls bots (a guest knows no more than that)
bool Application::is_bot_seat(uint8_t seat) const {
    if (seat >= 4) return false;
    if (network_active()) return net_->room().slots[seat].state == net::SlotState::Bot;
    return bot_spec_of(seat) != nullptr;
}

// Why a bot declined the local player's invitation: the original's "... rejected teaming up" says that it did, never why, so ONE chat-log line follows it (docs/BOT_PLAY.md, "Alliances"), from the rule
// the bot answers by (ai::team_up_answer) asked of the world as it is now. Nothing for any other event, a person's answer, or a rule that would accept now.
std::string Application::declined_team_up_note(const sim::NewsEvent& event) const {
    if (event.string_id != sim::strings::kTeamRejected || !is_bot_seat(event.subject)) return std::string();      // (the HUD hands over only the local player's events)
    const ai::BotSpec* spec = bot_spec_of(event.subject);
    if (spec != nullptr && spec->kind == "worker") return ai::kWorkerNeverTeamsUpText;
    const ai::BotView view = ai::BotView::build(sim_, event.subject);
    return ai::team_up_decline_text(ai::team_up_answer(view, local_player_id_), sim_.get_player_name(event.subject));
}

void Application::leave_network_match() {
    if (net_) net_->leave();                                   // (Leave is sent, the key is let go of; the page navigates away in the same breath)
}

bool Application::room_choice_applies() const noexcept {
#if !defined(__EMSCRIPTEN__)
    if (!on_back_to_room_ && !on_back_to_hub_ && (!replay_mode_ || watching_own_match_)) {
        if (launched_from_external_lobby()) return true;
        if (menu_enabled_) return true;
        if (!config_.headless && config_.start_in_map_select) return true;
    }
#endif
    return on_back_to_room_ && on_back_to_hub_ && network_active() && !net_->join_target().room.empty() && net_->my_seat() < sim::MAX_PLAYERS;
}

void Application::back_to_room() {
    reset_potg_and_replay_watch();
    if (on_back_to_room_ && on_back_to_room_()) return;        // (the page took the tab to the room: the seat is kept there for the rematch)
#if !defined(__EMSCRIPTEN__)
    if (!on_back_to_room_ && !on_back_to_hub_) {
        if (launched_from_external_lobby()) {
            std::cerr << "[ANTS_EXIT_ACTION] back_to_lobby\n" << std::flush;
            stop_bots();
            net_end_session(std::string());
            net_.reset();
            is_running_ = false;
            return;
        }
        if (network_active()) {
            const bool was_host = net_->is_host();
            const uint16_t prev_listen_port = net_->listen_port();
            const net::JoinTarget target = net_->join_target();
            const net::RoomMsg prev_room = net_->room();
            const bool was_lobby = prev_room.lobby();
            const bool was_public = prev_room.is_public();
            const std::string room_code = !current_room_code_.empty() ? current_room_code_ : target.room;
            const std::string saved_name = !player_name_.empty() ? player_name_ : local_player_name_;
            const CustomTeamColors saved_colors = config_.custom_team_colors;
            const uint8_t prev_mode = prev_room.mode;
            const bool prev_fog = prev_room.fog;
            const bool prev_explored = prev_room.explored_start;
            const LocalTeams prev_teams = was_lobby ? prev_room.teams() : net_->effective_teams();
            const std::string prev_map = !prev_room.map_name.empty()
                ? prev_room.map_name
                : std::filesystem::path(config_.default_map_path).filename().string();
            net::FillPlan prev_fill{};
            if (was_lobby) {
                for (size_t s = 0; s < sim::MAX_PLAYERS; ++s) {
                    prev_fill.level[s] = net::plan_fill_level(prev_room.plan[s]);
                }
            } else {
                prev_fill = config_.fill_bots;
            }
            const std::vector<ai::BotSpec> saved_bots = config_.bots;

            stop_bots();
            net_end_session(std::string());
            net_.reset();
            net_notice_.clear();
            scorecard_.hide();
            hud_.close_quit_dialog();
            hud_.close_quick_help();
            hud_.release_input();
            hud_.set_menu_latched(false);
            if (menu_panel_) menu_panel_->close();
            game_menu_open_ = false;
            game_menu_closing_ = false;
            wheel_.reset();

            config_.game_mode = prev_mode;
            map_select_.set_fog_of_war(prev_fog, prev_explored);
            set_fill_bots(prev_fill);
            set_start_teams(was_lobby ? LocalTeams{} : prev_teams);
            apply_custom_team_colors(saved_colors, false);
            apply_player_name(saved_name);

            if (!room_code.empty()) {
                const ServerAddress srv = server_address_from_target(target, start_menu_.server());
                net::CreateBlock block{};
                block.map_name = net::valid_map_name(prev_map) ? prev_map : std::string();
                block.seats = 4;
                block.flags = was_lobby
                    ? static_cast<uint8_t>(net::kCreateLeaderStarts | net::kCreateLobby)
                    : (prev_room.leader_starts() ? net::kCreateLeaderStarts : uint8_t{0});
                block.set_teams(prev_teams);
                block.room_title = was_lobby ? net::sanitize_room_title(prev_room.room_title) : std::string();

                abort_menu_connection();
                menu_conn_ = MenuConnection{};
                menu_conn_.stage = MenuConnection::Stage::Lookup;
                menu_conn_.hosting = false;
                menu_conn_.lobby_bootstrap = was_lobby;
                menu_conn_.from_online_lobbies = menu_enabled_ && use_ui_3d();
                menu_conn_.want_public = was_public;
                menu_conn_.host_slot = std::max(0, parse_room_slot(room_code));
                menu_conn_.host_retries = 0;
                menu_conn_.room = room_code;
                menu_conn_.name = effective_online_player_name(saved_name);
                menu_conn_.server = srv;
                menu_conn_.label = server_display(srv);
                menu_conn_.players = 4;
                menu_conn_.create = block;
                menu_conn_.initial_fill = prev_fill;
                menu_conn_.initial_teams = prev_teams;
                menu_conn_.initial_title = block.room_title;
                retarget_map_fetcher_for_server(srv);

                if (menu_conn_.from_online_lobbies) {
                    enter_online_lobbies("Returning to Lobby " + room_code + "...");
                } else {
                    enter_map_select();
                    show_setup_notice("Returning to room " + room_code + "...");
                }
                if (background_stepping_) pending_music_ = PendingMusic::Intro;
                else start_intro_music();

                if (!target.resolved.empty()) {
                    menu_conn_.resolved_address = target.resolved;
                    if (was_lobby) start_bootstrap_connect();
                } else {
                    host_lookup_.start(srv.host, config_.host_resolver, config_.host_launcher);
                }
                return;
            }

            if (was_host) {
                net_ = std::make_unique<net::NetGame>(sim_);
                if (config_.net_link_maker) net_->set_link_maker_for_test(config_.net_link_maker);
                net_->set_discovery(config_.lan_port, config_.net_loopback_only);
                net_->set_game_version(std::string(VERSION_STRING));
                if (config_.net_platform != 0) net_->set_platform(config_.net_platform);
                const uint16_t host_port = config_.net_port != 0 ? config_.net_port : prev_listen_port;
                bool hosted = net_->host(host_port, saved_name, config_.net_loopback_only);
                if (!hosted && host_port != config_.net_port) {
                    hosted = net_->host(config_.net_port, saved_name, config_.net_loopback_only);
                }
                if (hosted) {
                    for (const ai::BotSpec& bot : saved_bots) {
                        (void)net_->add_bot(bot.seat, ai::bot_display_name(bot));
                    }
                    attach_net();
                    net_->set_mode(prev_mode);
                    net_->set_fog(prev_fog, prev_explored);
                    if (!prev_map.empty()) net_->set_map(prev_map);
                    enter_map_select();
                    sync_room_view();
                } else {
                    net_.reset();
                    enter_map_select();
                    show_setup_notice("Could not reopen the LAN room.");
                }
                if (background_stepping_) pending_music_ = PendingMusic::Intro;
                else start_intro_music();
                return;
            }

            if (!target.address.empty()) {
                net_ = std::make_unique<net::NetGame>(sim_);
                if (config_.net_link_maker) net_->set_link_maker_for_test(config_.net_link_maker);
                if (config_.net_platform != 0) net_->set_platform(config_.net_platform);
                if (net_->join(target.address, target.port, saved_name, config_.net_seat)) {
                    attach_net();
                    enter_map_select();
                    sync_room_view();
                } else {
                    net_.reset();
                    enter_map_select();
                    show_setup_notice("Could not reconnect to the host.");
                }
                if (background_stepping_) pending_music_ = PendingMusic::Intro;
                else start_intro_music();
                return;
            }
        }
        if (menu_enabled_ || config_.start_in_map_select) {
            return_to_map_select();
            return;
        }
    }
#endif
    back_to_hub();                                             // (no seat is kept for this player: the way out is the front page, as the results' Leave Game went before the choice)
}

void Application::back_to_hub() {
    leave_network_match();
    reset_potg_and_replay_watch();
#if !defined(__EMSCRIPTEN__)
    if (!on_back_to_room_ && !on_back_to_hub_) {
        if (launched_from_external_lobby()) {
            std::cerr << "[ANTS_EXIT_ACTION] back_to_hub\n" << std::flush;
            is_running_ = false;
            return;
        }
        if (menu_enabled_) {
            return_to_start_menu(std::string());
            return;
        }
        is_running_ = false;
        return;
    }
#endif
    if (on_back_to_hub_) on_back_to_hub_();
}

#if defined(__EMSCRIPTEN__)
// The page that holds the game itself (not a frame of another page) has the room and the front page to go to
void Application::connect_page_exits() {
    if (ants_page_is_a_frame()) return;
    set_page_exits([]() { return ants_leave_to_room() != 0; }, []() { if (ants_leave_to_hub() == 0) ants_go_to_front_page(); });
}
#endif

void Application::quit() {
    if (replay_mode_ && !watching_own_match_) {                                        // (the results' Leave Game, the quit dialog's Yes: back to the page's list of matches)
        leave_replay();
        return;
    }
    if (menu_enabled_) start_menu_.flush();                    // (a name that was typed and not written yet)
#if defined(__EMSCRIPTEN__)
    // The browser leaves a game for the site's front page, where the page's Menu button goes too: a room is left at once (the seat is dropped, not held for a page that is gone). A game in a frame of
    // another page (the site's lobby page) has no menu to go to: it is back at its setup screen (return_to_map_select leaves the room), or the frame loads again.
    // The results screen of a lobby room's match is the exception: its "Back to the room" (and, on the original's page, Leave Game) goes back to the room (the seat is kept for the rematch: the page hands it to the
    // front page, as the strip's own button does); its "Back to Ants & Uncles" is back_to_hub.
    if (!ants_page_is_a_frame()) {
        if (ants_leave_to_room()) return;
        leave_network_match();
        ants_go_to_front_page();
        return;
    }
    if (state_ == AppState::Playing || scorecard_.is_open()) {
        return_to_map_select();
    } else {
        if (net_) net_->leave();
        emscripten_run_script("if (window.antsPlayerLeave && typeof window.antsPlayerLeave.disarm === 'function') window.antsPlayerLeave.disarm(); window.location.reload();");
    }
#else
    // Interactive desktop play returns to the Map Selection lobby when leaving a single-player match
    // or post-match scorecard; only Start Menu's Quit button or OS window close (SDL_QUIT) exits
    // the entire application. Direct-CLI networked runs (where `network_active()` is true without
    // Start Menu; menu-launched network matches return to Start Menu in `leave_game()`) exit cleanly
    // instead of stranding the user on a local Map Select screen.
    const bool lobby_available = !launched_from_external_lobby() &&
                                 !network_active() &&
                                 (menu_enabled_ || config_.start_in_map_select);
    if (lobby_available && (state_ == AppState::Playing || scorecard_.is_open())) {
        return_to_map_select();
        return;
    }
    if (launched_from_external_lobby() && !on_back_to_room_ && !on_back_to_hub_ && !match_running()) {
        back_to_room();
        return;
    }
    if (net_) net_->leave();
    is_running_ = false;
#endif
}

// The setup screen is created (again): its labels stay empty until its refresh, 500 ms later
void Application::enter_map_select() {
    state_ = AppState::MapSelect;
    opening_fly_in_.reset();
    scorecard_vignette_.reset();
    apply_match_fullscreen(false);
    update_mouse_grab();
    update_picture();                                        // (the whole canvas, as every screen)
    refresh_transition_cursor();
    closing_click_pending_ = false;                          // (close_quick_help() sets it after this call)
    map_select_.enter();
    pending_setup_map_name_.clear();
    if (map_catalog_.running()) map_catalog_.refresh_now();
    if (launch_sync_active()) {
        launch_sync_backdrop_map_.clear();
        sync_launch_sync_3d();
        launch_sync_3d_.enter(!config_.headless);
        if (use_ui_3d()) {
            const std::string& locked_path = launch_sync_3d_.view().map_full_path;
            const std::string bg_path = !locked_path.empty() ? locked_path : menu_showcase_map_path();
            launch_sync_backdrop_map_ = bg_path;
            menu_backdrop_3d_.activate(bg_path, ui_3d::MenuBackdrop3D::Mode::MapSelect);
        }
        if (mouse_has_moved_ && !pointer_outside_) {
            launch_sync_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h);
        }
    } else if (use_ui_3d()) {
        sync_map_select_3d_settings();
        map_select_3d_.enter(!config_.headless);
        if (!play_pending_) {
            const std::string chosen = map_select_3d_.selected_map_path();
            menu_backdrop_3d_.activate(!chosen.empty() ? chosen : menu_showcase_map_path(),
                                       ui_3d::MenuBackdrop3D::Mode::MapSelect);
        }
        if (mouse_has_moved_ && !pointer_outside_) {
            map_select_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h);
        }
    } else if (mouse_has_moved_ && !pointer_outside_) {
        map_select_.handle_mouse_motion(mouse_screen_x_, mouse_screen_y_);
    }
    if (play_pending_) {                                     // --play: the first visit of the setup screen is its START (the match, the dialog, the sounds); the way back after it is the screen
        play_pending_ = false;
        if (!start_game(config_.default_map_path) && use_ui_3d()) {
            const std::string chosen = map_select_3d_.selected_map_path();
            menu_backdrop_3d_.activate(!chosen.empty() ? chosen : menu_showcase_map_path(),
                                       ui_3d::MenuBackdrop3D::Mode::MapSelect);
        }
    }
}

// The loading screen ends: the start menu when this run has one, else the screens that follow it
void Application::finish_loading() {
    if (menu_enabled_) {
        enter_start_menu();
        return;
    }
    show_opening_screens();
}

// The quick help when the option asks for it, else the setup screen: what follows the loading screen of a game without a menu, and the menu's Continue
void Application::show_opening_screens() {
    if (hud_.is_quick_help_enabled() && !use_ui_3d()) {
        state_ = AppState::QuickHelp;
        update_picture();                                    // (the quick help is the whole canvas too: its wide page, or the original's own page)
        quick_help_start_.reset();
        if (mouse_has_moved_ && !pointer_outside_) quick_help_start_.on_move(mouse_screen_x_, mouse_screen_y_);       // the pointer goes to the new window at once (see enter_map_select)
    } else {
        enter_map_select();
    }
}

void Application::return_to_map_select() {
    reset_potg_and_replay_watch();
    stop_bots();
    if (network_active() || (net_ && map_select_.room().networked)) {
        net_end_session(net_notice_);                     // leaving a match leaves the room: the local setup screen follows (and the match's file is made there); the setup screen after a room is the local game's: also when the room was left first
    } else {
        finish_recording();                               // (a match that is left keeps its file when something happened in it; the file of one that ended stays offered until the next match begins)
    }
    net_notice_.clear();
    scorecard_.hide();
    hud_.close_quit_dialog();
    hud_.close_quick_help();
    hud_.release_input();
    hud_.set_menu_latched(false);
    if (menu_panel_) menu_panel_->close();
    game_menu_open_ = false;
    game_menu_closing_ = false;
    wheel_.reset();
    enter_map_select();
    update_picture();
    if (background_stepping_) pending_music_ = PendingMusic::Intro;      // (a hidden page starts no music: it does when the page is shown)
    else start_intro_music();                                  // (the pointer is one global in the original: it is neither reset nor moved here)
}

bool Application::launch_sync_active() const noexcept {
    if (state_ != AppState::MapSelect || !net_) return false;
    if (config_.launch_sync) return true;
    if (launched_from_external_lobby() && !current_room_code_.empty()) return true;
    if (!use_ui_3d() || !net_->active()) return false;
    const net::NetGame::Phase phase = net_->phase();
    if (phase == net::NetGame::Phase::Loading) return true;
    if (phase == net::NetGame::Phase::Room && net_->room().lobby() && net_->room().starting()) return true;
    return false;
}

void Application::sync_launch_sync_3d() {
    if (!net_) return;
    ui_3d::LaunchSyncView view{};
    view.from_external_lobby = config_.launch_sync || launched_from_external_lobby();
    view.room_code = !current_room_code_.empty() ? current_room_code_ : net_->join_target().room;
    view.lobby_number = static_cast<uint32_t>(std::max(0, parse_room_slot(view.room_code)));
    view.lighting_preset = renderer_ ? renderer_->lighting_preset_3d() : render3d::LightingPreset::Day;
    view.custom_colors = config_.custom_team_colors;

    auto apply_packed_colors = [&](const net::PackedTeamColors& packed) {
        const bool any_set = std::any_of(packed.begin(), packed.end(), [](uint32_t c) { return c != 0u; });
        if (any_set) {
            view.custom_colors = team_colors::unpack_wire_colors(packed);
        }
    };

    const net::NetGame::Phase phase = net_->phase();
    if (phase == net::NetGame::Phase::Connecting) {
        view.stage = ui_3d::LaunchSyncStage::Connecting;
        if (config_.net_create && !config_.net_create->map_name.empty()) {
            view.map_filename = config_.net_create->map_name;
        }
        view.game_mode = config_.game_mode;
        const uint8_t own = net_->my_seat() < 4 ? net_->my_seat()
                          : (config_.net_seat < 4 ? config_.net_seat
                          : (local_player_id_ < 4 ? local_player_id_ : uint8_t{0}));
        for (uint8_t s = 0; s < 4; ++s) {
            view.seats[s].seat = s;
            if (s == own) {
                view.seats[s].name = !player_name_.empty() ? player_name_ : std::string("Player");
                view.seats[s].status = ui_3d::LaunchSeatStatus::Loading;
                view.seats[s].is_local = true;
#if defined(__EMSCRIPTEN__)
                view.seats[s].is_web = true;
                view.seats[s].progress = 99;
#else
                view.seats[s].is_desktop = true;
#endif
            }
        }
        view.status_detail = !view.room_code.empty()
            ? ("Connecting to room " + view.room_code + "...")
            : std::string("Connecting to game server...");
    } else if (phase == net::NetGame::Phase::Loading) {
        view.stage = ui_3d::LaunchSyncStage::LoadingMatch;
        const net::StartMsg& start = net_->start_info();
        const net::RoomMsg& room = net_->room();
        view.room_title = room.room_title;
        view.is_public = room.is_public();
        view.map_filename = !start.map_name.empty() ? start.map_name : room.map_name;
        view.game_mode = start.mode;
        view.fog_of_war = start.fog;
        view.seat_teams = start.seat_teams;
        if (start.lighting <= net::kLastLighting) {
            view.lighting_preset = static_cast<render3d::LightingPreset>(start.lighting);
        }
        apply_packed_colors(start.custom_colors);
        const uint8_t my_seat = net_->my_seat();
        const std::optional<uint32_t> own_ping = net_->ping_ms();
        for (uint8_t s = 0; s < uint8_t{4}; ++s) {
            ui_3d::LaunchSyncSeatView& sv = view.seats[s];
            sv.seat = s;
            sv.is_local = (s == my_seat);
            sv.team = sim::seat_team_at(start.seat_teams, s);
            if (((static_cast<unsigned>(start.roster) >> s) & 1u) != 0u) {
                sv.name = !start.names[s].empty() ? start.names[s] : room.slots[s].name;
                const bool is_bot = ai::is_reserved_bot_name(sv.name) || room.slots[s].state == net::SlotState::Bot;
                if (is_bot) {
                    sv.status = ui_3d::LaunchSeatStatus::BotReady;
                } else {
                    const uint8_t plat = start.platforms[s] != uint8_t{0} ? start.platforms[s] : room.slots[s].platform;
                    sv.is_web = (static_cast<unsigned>(plat) & static_cast<unsigned>(net::kPlatformBrowser)) != 0u;
                    sv.is_desktop = !sv.is_web && (plat != uint8_t{0} || sv.is_local);
                    sv.is_leader = (s == room.leader);
                    if (sv.is_local && !map_wait_.empty()) sv.progress = 99;
                    sv.status = (sv.is_local && !map_wait_.empty())
                        ? ui_3d::LaunchSeatStatus::Loading
                        : ui_3d::LaunchSeatStatus::Connected;
                    if (sv.is_local) {
                        if (own_ping) sv.ping_ms = static_cast<int32_t>(std::min<uint32_t>(*own_ping, 999u));
                    } else if (room.slots[s].rtt_ms != net::kRttUnknown) {
                        sv.ping_ms = static_cast<int32_t>(std::min<uint16_t>(room.slots[s].rtt_ms, uint16_t{999}));
                    }
                }
            } else {
                sv.status = (room.lobby() && room.plan[s] == net::PlanKind::Nobody)
                    ? ui_3d::LaunchSeatStatus::Closed
                    : ui_3d::LaunchSeatStatus::Empty;
            }
        }
        view.status_detail = !map_wait_.empty()
            ? ("Downloading map " + map_wait_ + "...")
            : std::string("All players connected - synchronizing match start...");
    } else if (phase == net::NetGame::Phase::Room) {
        const net::RoomMsg& room = net_->room();
        const bool is_starting = room.starting();
        view.stage = (!is_starting && room.lobby() && view.from_external_lobby)
            ? ui_3d::LaunchSyncStage::Cancelled
            : ui_3d::LaunchSyncStage::WaitingForPlayers;
        view.room_title = room.room_title;
        view.is_public = room.is_public();
        view.map_filename = room.map_name;
        view.game_mode = room.mode;
        view.fog_of_war = room.fog;
        view.seat_teams = room.seat_teams;
        if (room.lighting != uint8_t{0} && room.lighting <= net::kLastLighting) {
            view.lighting_preset = static_cast<render3d::LightingPreset>(room.lighting);
        }
        apply_packed_colors(room.custom_colors);
        const uint8_t my_seat = net_->my_seat();
        const std::optional<uint32_t> own_ping = net_->ping_ms();
        std::vector<std::string> waiting_names;
        for (uint8_t s = 0; s < uint8_t{4}; ++s) {
            ui_3d::LaunchSyncSeatView& sv = view.seats[s];
            const net::SlotState st = room.slots[s].state;
            sv.seat = s;
            sv.is_local = (s == my_seat);
            sv.team = sim::seat_team_at(room.seat_teams, s);
            if (st == net::SlotState::Host || st == net::SlotState::Client) {
                sv.name = !room.slots[s].name.empty()
                    ? room.slots[s].name
                    : ("Player " + std::to_string(static_cast<unsigned>(s) + 1u));
                const uint8_t plat = room.slots[s].platform;
                sv.is_web = (static_cast<unsigned>(plat) & static_cast<unsigned>(net::kPlatformBrowser)) != 0u;
                sv.is_desktop = !sv.is_web && (plat != uint8_t{0} || sv.is_local);
                sv.is_leader = (s == room.leader);
                const bool in_game = !room.lobby() || room.seat_in_game(s) || sv.is_local;
                sv.status = in_game ? ui_3d::LaunchSeatStatus::Connected : ui_3d::LaunchSeatStatus::Loading;
                if (!in_game) {
                    sv.progress = room.launch_progress[s];
                    waiting_names.push_back(sv.name);
                } else if (sv.is_local) {
                    if (own_ping) sv.ping_ms = static_cast<int32_t>(std::min<uint32_t>(*own_ping, 999u));
                } else if (room.slots[s].rtt_ms != net::kRttUnknown) {
                    sv.ping_ms = static_cast<int32_t>(std::min<uint16_t>(room.slots[s].rtt_ms, uint16_t{999}));
                }
            } else if (st == net::SlotState::Bot) {
                sv.name = !room.slots[s].name.empty() ? room.slots[s].name : std::string("Bot");
                sv.status = ui_3d::LaunchSeatStatus::BotReady;
            } else if (room.lobby() && !room.fog && net::plan_fill_level(room.plan[s]) != net::FillLevel::None) {
                sv.name = net::fill_bot_name(net::plan_fill_level(room.plan[s]));
                sv.status = ui_3d::LaunchSeatStatus::BotReady;
            } else if (room.lobby() && room.plan[s] == net::PlanKind::Nobody) {
                sv.status = ui_3d::LaunchSeatStatus::Closed;
            } else {
                sv.status = ui_3d::LaunchSeatStatus::Empty;
            }
        }
        if (view.stage == ui_3d::LaunchSyncStage::Cancelled) {
            const std::vector<net::ChatLine>& lines = net_->pregame_chat();
            for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
                if (it->notice() && !it->text.empty()) {
                    view.status_detail = it->text;
                    break;
                }
            }
            if (view.status_detail.empty()) {
                view.status_detail = "The match start was cancelled. Return to the lobby to try again.";
            }
        } else if (waiting_names.size() == 1u) {
            view.status_detail = "Waiting for " + waiting_names[0] + " to finish loading...";
        } else if (waiting_names.size() > 1u) {
            view.status_detail = "Waiting for " + waiting_names[0] + " and " +
                                 std::to_string(waiting_names.size() - 1u) + " others to finish loading...";
        } else {
            view.status_detail = "All players connected - starting match...";
        }
    } else {
        view.stage = ui_3d::LaunchSyncStage::Failed;
        view.status_detail = !net_->status_text().empty()
            ? net_->status_text()
            : std::string("The connection to the match was lost.");
    }

    if (!view.map_filename.empty()) {
        view.map_title = ui_3d::LaunchSync3D::format_map_title(view.map_filename);
        view.map_full_path = resolve_local_map_path(view.map_filename, 0u);
        if (const ui_3d::MapCatalogEntry* entry = map_select_3d_.find_entry_by_filename(view.map_filename)) {
            if (entry->width > 0u) view.map_width = entry->width;
            if (entry->height > 0u) view.map_height = entry->height;
            if (entry->minutes > 0u) view.map_minutes = entry->minutes;
            if (view.map_full_path.empty() && !entry->full_path.empty()) view.map_full_path = entry->full_path;
            view.map_preview_png = map_select_3d_.resolve_preview_png_path(*entry, true);
        }
        if (use_ui_3d() && !view.map_full_path.empty() && view.map_full_path != launch_sync_backdrop_map_) {
            launch_sync_backdrop_map_ = view.map_full_path;
            menu_backdrop_3d_.select_map(view.map_full_path, ui_3d::MenuBackdrop3D::Mode::MapSelect);
        }
    }

    launch_sync_3d_.set_view(view);
}

} // namespace ants::app
