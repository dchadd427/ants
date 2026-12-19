// The simulation inside the application (application.hpp): the orders that the input has given, the step of the engine, what follows a tick (the HUD, the computer players, the hash), the end of a match.

#include <iostream>

#include "ants_app/application.hpp"

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>

// Tells the page that embeds this game (the site's lobby page) the tick and the state hash (high word first, 16 hex digits). A game in a frame posts to its parent; a game in
// a window of its own posts on the broadcast channel "ants-sync" of its origin, with its room code, for the page that opened it or any page of the site that listens.
// EM_JS and not EM_ASM: the `$0` of EM_ASM is a warning under -Wpedantic.
extern "C" {
EM_JS(void, ants_post_sync_to_parent, (int seat, int tick, int hash_high, int hash_low), {
    var hash = (hash_high >>> 0).toString(16).padStart(8, '0') + (hash_low >>> 0).toString(16).padStart(8, '0');
    if (window.parent !== window) {
        window.parent.postMessage({ants: 'sync', seat: seat, tick: tick, hash: hash}, location.origin);
    } else if (typeof BroadcastChannel !== "undefined") {
        try {
            if (!window.antsSyncChannel) window.antsSyncChannel = new BroadcastChannel("ants-sync");
            window.antsSyncChannel.postMessage({ants: "sync", seat: seat, tick: tick, hash: hash, room: new URLSearchParams(location.search).get("room") || ""});
        } catch (e) {}
    }
});
}
#endif

namespace ants::app {

// The orders that input has given the predicted engine since the last look are felt from this frame (net::FeltDelayMeter). Every order of the player is a mouse button or a key, and those two
// handlers look when they are done.
void Application::note_orders() {
    const uint64_t taken = net_ != nullptr && net_->prediction() != nullptr ? net_->prediction()->stats().commands_predicted : 0u;
    for (; orders_seen_ < taken; ++orders_seen_) felt_delay_.on_order(frame_ms());
    orders_seen_ = taken;
}

// Where an attack order on an ant that the picture drew from the confirmed engine aims: the predicted engine's tile for that ant (others_view.hpp, aim_at_predicted_ant)
bool Application::aimed_tile(const sim::AntSnapshot& picked, sim::TileCoord& tile) {
    if (!others_view_active() || !others_aim_) return false;
    return aim_at_predicted_ant(view_sim().get_world_state(), local_player_id_, picked, tile);
}

sim::SimulationEngine& Application::input_sim() {
    sim::SimulationEngine& view = view_sim();             // (asking for the engine is where a stale prediction is rebuilt)
    shown_world();                                        // (the HUD looks at the picture's world: made for this moment, or let go of)
    return view;
}

const sim::WorldState& Application::shown_world() {
    sim::SimulationEngine& view = view_sim();
    const sim::WorldState& predicted = view.get_world_state();
    if (!others_view_active()) {
        hud_.set_shown_world(nullptr);                    // (the picture is the shown engine's own world: nothing is made, nothing is copied)
        return predicted;
    }
    const net::Prediction::Stats& stats = net_->prediction()->stats();
    OthersView::Stamp stamp;                              // (the engines change by a tick, a rebuild of the predicted one, or an order that it was given)
    stamp.shown_tick = static_cast<uint64_t>(view.current_tick());
    stamp.confirmed_tick = static_cast<uint64_t>(sim_.current_tick());
    stamp.rebuilds = stats.rebuilds;
    stamp.starts = stats.starts;
    stamp.orders = stats.commands_predicted;
    const sim::WorldState& world = others_view_.compose(predicted, sim_.get_world_state(), local_player_id_, stamp);
    hud_.set_shown_world(&world);
    return world;
}

sim::SimulationEngine& Application::view_sim() {
    if (replay_mode_) return sim_;
    return network_active() ? net_->view_engine() : sim_;       // (the confirmed engine while the prediction is off, and in every game of one machine)
}

void Application::update_simulation(float dt) {
    if (state_ == AppState::Loading) {
        tick_accumulator_ += dt;
        while (tick_accumulator_ >= 0.050f) {
            intro_ticks_++;
            tick_accumulator_ -= 0.050f;
            if (intro_ticks_ >= 30) {
                finish_loading();
                break;
            }
        }
        return;
    }
    if (state_ == AppState::QuickHelp) {
        return;
    }

    if (state_ == AppState::MapSelect || state_ == AppState::StartMenu || state_ == AppState::OnlineLobbies || is_paused_) {
        return;
    }

    track_look_around();                                              // (the countdown card turns see-through while the view moves)

    // The damage and heal numbers' clock: real time, while the match or the replay runs (a pause stops it, so a number stays where it is)
    if (state_ == AppState::Playing && !(replay_mode_ && replay_paused_) && !(network_active() && net_->paused())) {
        health_clock_ms_ += static_cast<double>(std::min(dt, 0.1f)) * 1000.0;
        hud_.set_attack_alert_clock_ms(static_cast<uint64_t>(std::max(0.0, health_clock_ms_)));
    }

    if (replay_mode_) {
        run_replay(dt);
        update_auto_camera(dt);
    } else if (network_active() && net_->phase() == net::NetGame::Phase::Playing) {
        // The ticks come from the lock-step runner (pump_network); only what shows between two ticks is advanced here
        tick_accumulator_ = static_cast<float>(net_->sub_tick_ms()) / 1000.0f;
        // The "Get ready" dialog of the match's start: no tick runs while it is up (the host seals the first turn kMatchStartDelayMs after the match began) and it ends with the first turn that
        // runs (post_tick). Meanwhile the HUD is stepped in real time, 50 ms at a time, so that its portrait moves and the wait does not look like a hang.
        tick_net_countdown();
        if (hud_.is_match_start_modal_active()) {
            start_dialog_clock_ms_ += static_cast<double>(dt) * 1000.0;
            while (start_dialog_clock_ms_ >= static_cast<double>(sim::TICK_MS) && hud_.is_match_start_modal_active()) {
                start_dialog_clock_ms_ -= static_cast<double>(sim::TICK_MS);
                hud_.update(view_sim().get_world_state(), 1);
            }
        }
    } else if (!network_active()) {                                  // (a game of the network that is not in a match, the second begin of a session while its NetGame starts again from nothing, has no tick of its own: its engine is the runner's)
        tick_accumulator_ += dt;
        while (tick_accumulator_ >= 0.050f) {
            if (hud_.is_match_start_modal_active()) {
                // A local game: the "Get ready" dialog counts REAL time, in the 50 ms steps of this clock (the HUD closes it after kMatchStartDialogMs of them), and the simulation waits for it: tick 0
                // runs on the step after the dialog's last one, the match's clock shows its full time behind the dialog, and the whole time of the match is playable (the original runs the clock
                // behind the dialog: a deliberate deviation, sim_engine.hpp)
                hud_.update(sim_.get_world_state(), 1);
                tick_local_countdown();
            } else if (!sim_.is_match_over()) {
                if (!local_match_reported_ && !network_active()) {              // the first tick of a game on this computer: told once (the web page has the server count it)
                    local_match_reported_ = true;
                    if (on_local_match_started_) on_local_match_started_();
                }
                sim_.tick();
                if (recorder_) recorder_->on_tick(sim_);
                live_stats_.on_tick(sim_);
                post_tick();
            }
            tick_accumulator_ -= 0.050f;
        }
    }

    // Update spatial audio listener position & 3D Camera zoom/extent listener (#430)
    audio_mixer_.set_listener_position(renderer_->camera().centre_world_x(),
                                       renderer_->camera().centre_world_y());      // (the middle of the world that the view shows, at any zoom: the exact middle, not the world pixel under a pixel's centre)
    if (renderer_ != nullptr && renderer_->is_view_3d_active()) {
        audio_mixer_.update_listener_3d(render3d::Camera3D::from_viewport_camera(renderer_->camera()));
    }

    if (renderer_) {
        renderer_->update_transient_effects(dt);
    }

}

// What one simulation tick shows: the HUD, the events of the tick, the sounds and, once, the end of the match.
void Application::post_tick() {
    // The first turn of a match of the network has executed: the ants can move now, and the "Get ready" dialog (which every machine opened when the match began, while the host waited for it)
    // is gone. (A local game's dialog ends before its first tick, in update_simulation.)
    if (hud_.is_match_start_modal_active()) hud_.dismiss_match_start_modal();
    const sim::SimulationEngine& shown = view_sim();        // (what the screen shows: with the prediction on, the predicted engine, a tick further for every tick)
    const auto& world = shown_world();                      // (its world; with the prediction on the other players' ants are the confirmed engine's)
    hud_.update(world, 1);
    // The first tick after a catch-up: the engine queued the sounds and news of every turn it ran without a picture. They are not played or said now (the news flashes of the chat log stay).
    const bool replayed = catch_up_backlog_;
    catch_up_backlog_ = false;
    // The damage and heal numbers read the CONFIRMED engine once per executed tick (a jump, the catch-up screen or the setting Off: nothing is made, and the starting hit points are taken again)
    if (!menu_settings_.health_changes || replayed || catch_up_screen_active()) {
        health_changes_.reset();
    } else {
        health_changes_.on_tick(sim_.get_world_state(), static_cast<uint32_t>(sim_.current_tick()), static_cast<int64_t>(health_clock_ms_), local_player_id_);
    }
    const uint64_t alert_now_ms = static_cast<uint64_t>(std::max(0.0, health_clock_ms_));
    if (replay_mode_ || hud_.view_only() || replayed || catch_up_screen_active() || sim_.is_match_over()) {
        hud_.reset_attack_alerts();
    } else {
        const bool play_alert_audio = hud_.observe_attack_alerts(
            sim_.get_world_state(), static_cast<uint32_t>(sim_.current_tick()), alert_now_ms);
        if (play_alert_audio && !background_stepping_) {
            audio_mixer_.play_sfx(kAttackAlertSoundId, 0.55f, 185, false, 0);
            audio_mixer_.notify_combat_intensity(0.55f);
        }
    }
    std::vector<sim::NewsEvent> tutorial_news;
    hud_.poll_sim_events(sim_, replayed, tutorial_active() ? &tutorial_news : nullptr);      // (the news are the confirmed engine's: they are told once, whatever was shown before)

    if (page_hidden_) ++hidden_ticks_;                       // (the console's line about a hidden period says how far the match went)
    if (net_ != nullptr && net_->predicting()) felt_delay_.on_tick_shown();      // (what an order of this frame did is in the picture now: the next frame that is drawn shows it)
    net::Prediction* prediction = net_ != nullptr ? net_->prediction() : nullptr;
    if (prediction != nullptr && prediction->stats().cooldowns != prediction_cooldowns_reported_) {
        prediction_cooldowns_reported_ = prediction->stats().cooldowns;
        std::cerr << "[Application] The prediction of your orders switched itself off for " << (prediction->cooldown_ticks_left() * sim::TICK_MS + 999u) / 1000u
                  << " s: its work took longer than its budget too often. The match goes on as it did without it, and the prediction tries again afterwards." << std::endl;
    }
    auto audio_events = sim_.poll_audio_events();            // (drained in every case: the queue must not grow)
    if (replay_mode_) {                                      // the camera of a replay reads what the engine says (every seat's cues, not only the ones a player would hear) and the ants that were hit
        auto_camera_.set_speed(replay_speed_);
        for (const sim::AudioEvent& cue : audio_events) auto_camera_.observe_cue(cue);
        auto_camera_.observe_world(world);
    }
    if (replayed) audio_events.clear();
    std::vector<sim::AudioEvent> predicted_cues;
    if (prediction != nullptr || !cue_router_.idle() || !steal_score_sync_.idle()) {
        // The cues of the own ants' own actions come from the predicted engine, when it runs the tick that makes them (in step with the picture), and the confirmed engine's copies of them
        // are dropped when they come; every other cue is the confirmed engine's (net::CueRouter). Own-thief steal score-down cues are also synchronized on the predicted raid-end tick so
        // scoredn.wav fires tightly with the base latch closing (StealScoreCueSync). The predicted engine's news are never told: the confirmed engine's are. Both routers run while there is
        // a prediction, and after it is gone for as long as a played cue still waits for its copy; with neither, every cue is the confirmed engine's as it was.
        const auto owns_in = [this](const sim::SimulationEngine& engine) {
            return [&engine, me = local_player_id_](uint32_t ant_id) {
                for (const auto& a : engine.get_world_state().ants) {
                    if (a.id == ant_id) return a.player_id == me;
                }
                return false;
            };
        };
        if (prediction != nullptr) {
            const std::vector<net::Prediction::PredictedAudio> raw_predicted = prediction->take_audio();
            predicted_cues = cue_router_.from_predicted(raw_predicted, owns_in(shown));
            std::vector<sim::AudioEvent> steal_cues = steal_score_sync_.from_predicted(raw_predicted, shown, local_player_id_);
            predicted_cues.insert(predicted_cues.end(), steal_cues.begin(), steal_cues.end());
            prediction->take_news();
        }
        const uint64_t confirmed_tick = sim_.current_tick() - 1;
        audio_events = cue_router_.from_confirmed(std::move(audio_events), confirmed_tick, owns_in(sim_));
        audio_events = steal_score_sync_.from_confirmed(std::move(audio_events), confirmed_tick);
    }
    if (tutorial_active()) {
        on_tutorial_sim_events(audio_events, tutorial_news);
    }
    if (!background_stepping_) {                             // a background step makes no sound: its events are dropped, not saved up
        audio_mixer_.ingest_simulation_events(predicted_cues, local_player_id_);
        audio_mixer_.ingest_simulation_events(audio_events, local_player_id_);
        const bool timed_match = (sim_.game_mode() == sim::GameMode::HighestScore);
        audio_mixer_.update_match_music_state(
            sim_.get_match_time_remaining_ms(), timed_match, !sim_.is_match_over(), 0.050f);
    }

#if defined(__EMSCRIPTEN__)
    // A page that embeds several games (the site's lobby page) shows that the machines stay in step: every 100 ticks the game tells its parent page the tick and the
    // state hash (the page compares the hashes of the same tick)
    if (!replay_mode_ && network_active() && sim_.current_tick() % 100 == 0) {
        const sim::StateHash h = sim_.state_hash();
        ants_post_sync_to_parent(static_cast<int>(local_player_id_), static_cast<int>(sim_.current_tick()), static_cast<int>(h.total >> 32), static_cast<int>(h.total & 0xFFFFFFFFu));
    }
#endif

    check_match_over();
    if (!replayed && !replay_mode_ && !hud_.view_only() && !catch_up_screen_active() &&
        !sim_.is_match_over() && hud_.has_active_special_queue()) {
        const OrdersNoted noted{*this};
        hud_.tick_special_queue(input_sim());
    }
    if (bots_ && !sim_.is_match_over()) bots_->on_tick(sim_);        // the computer players, last: they act on the world that this tick made
}

void Application::open_match_scorecard(const sim::MatchResult& result,
                                       uint8_t seat,
                                       sim::GameMode mode,
                                       const MatchReport& report,
                                       bool room_choice) {
    scorecard_.set_report(report);
    scorecard_.set_watch_available(can_watch_play());            // (the Play of the game's Watch: only where the recording of this match can be opened)
    scorecard_.set_room_choice(room_choice);                     // (a lobby room's match, on the page itself: "Back to the room" and "Back to Ants & Uncles" in place of Leave Game)
    scorecard_.show(result, seat, mode);                         // "Waiting for scores..."; the cue plays when the rows appear (update_scorecard)
    update_picture();                                            // the results are the whole canvas (their wide page, or the original's own page)
    (void)audio_mixer_.set_biome_ambience(AudioBiome::None);
    audio_mixer_.reset_music_intensity();
    const MusicRoute end_route = result.is_winner(seat) ? MusicRoute::Victory : MusicRoute::Defeat;
    if (background_stepping_) {
        pending_music_ = PendingMusic::Closed;                   // (a hidden page changes no sound: the music closes when the page is shown)
    } else if (audio_mixer_.has_music_route_track(end_route)) {
        music_open_ = false;
        midi_player_.stop();
        (void)audio_mixer_.play_music_route(end_route, 0.35f);
    } else {
        close_music();                                           // FUN_010226da closes the music sequencer at once (0x1022714); nothing restarts it
    }
    music_resume_on_activate_ = false;
}

void Application::check_match_over() {
    if (!sim_.is_match_over() || match_over_handled_) return;
    match_over_handled_ = true;
    others_view_.forget();                                       // (the match is over: the world of both engines that it last showed is let go of, and no later match, or look, starts from it)
    if (watching_own_match_) {
        potg_active_ = false;
        potg_overlay_.active = false;
        potg_overlay_.skip_hovered = false;
        potg_overlay_.skip_pressed = false;
        local_player_id_ = watched_local_seat_;
        open_match_scorecard(watched_match_result_, watched_local_seat_, watched_game_mode_, watched_report_, watched_room_choice_);
        return;
    }
    finish_recording();                                          // (the replay is the match as it ended: every command and every tick are in it)
    live_stats_.finish(sim_, local_player_id_);                  // (the numbers of the results: counted for every tick of the match, or not at all; before the screen opens)
    const auto& world = sim_.get_world_state();
    const MatchReport report = live_stats_.report();
    const bool room_choice = room_choice_applies();
    watched_match_result_ = world.match_result;
    watched_game_mode_ = world.game_mode;
    watched_local_seat_ = local_player_id_;
    watched_report_ = report;
    watched_room_choice_ = room_choice;
    if (on_match_over_ && network_active() && !net_->join_target().room.empty() && net_->my_seat() < sim::MAX_PLAYERS) {      // (a server's room: the page may offer the rematch, with the key that is still kept)
        const std::function<void(const std::string&)> fn = on_match_over_;
        fn(match_over_json(net_->join_target().room, net_->my_seat(), net_->start_info(), world.match_result));
    }
    if (net_) net_->freeze();                                    // the host stops sealing turns (and the key is let go of: the room is over)
    if (should_auto_play_potg(report) && start_potg_playback(report.play, true)) {
        return;
    }
    scorecard_.set_report(report);
    scorecard_.set_watch_available(can_watch_play());            // (the Play of the game's Watch: only where the recording of this match can be opened)
    scorecard_.set_room_choice(room_choice);                     // (a lobby room's match, on the page itself: "Back to the room" and "Back to Ants & Uncles" in place of Leave Game; checked while the seat is still known)
    scorecard_.show(world.match_result, local_player_id_, world.game_mode);       // "Waiting for scores..."; the cue plays when the rows appear (update_scorecard)
    update_picture();                                            // the results are the whole canvas (their wide page, or the original's own page)
    (void)audio_mixer_.set_biome_ambience(AudioBiome::None);
    audio_mixer_.reset_music_intensity();
    const MusicRoute end_route = world.match_result.is_winner(local_player_id_) ? MusicRoute::Victory : MusicRoute::Defeat;
    if (background_stepping_) {
        pending_music_ = PendingMusic::Closed;                   // (a hidden page changes no sound: the music closes when the page is shown)
    } else if (audio_mixer_.has_music_route_track(end_route)) {
        music_open_ = false;
        midi_player_.stop();
        (void)audio_mixer_.play_music_route(end_route, 0.35f);
    } else {
        close_music();                                           // FUN_010226da closes the music sequencer at once (0x1022714); nothing restarts it
    }
    music_resume_on_activate_ = false;
}

// Once per frame: a match that has ended without a tick of this application (a command, a drop-out) opens the results screen too; the screen's clock builds its
// rows, and with them the one cue of the machine, 250 ms after it opened
void Application::update_results(float dt) {
    update_picture();                                            // (the results screen is the whole canvas, whoever opened it)
    if (state_ == AppState::Playing) check_match_over();
    if (!scorecard_.is_open()) {
        scorecard_vignette_.reset();
        return;
    }
    if (use_ui_3d() && renderer_) {
        if (!scorecard_vignette_.active()) {
            interrupt_opening_fly_in();
            const float floor_z = std::max(zoom::kSmallest, zoom::floor_zoom(zoom_fit()));
            scorecard_vignette_.begin(renderer_->camera().zoom, floor_z, config_.headless);
        } else {
            scorecard_vignette_.update(dt);
        }
        const LayoutRect view = layout_.view();
        renderer_->camera().set_zoom(scorecard_vignette_.current_zoom(), view.w / 2, view.h / 2,
                                     current_level_.width(), current_level_.height());
    }
    scorecard_.update(dt);
    if (mouse_has_moved_ && !pointer_outside_) scorecard_.handle_mouse_motion(mouse_screen_x_, mouse_screen_y_);   // the INPUT task's poll: the Leave button that appears under a resting pointer hovers
    const uint32_t cue = scorecard_.get_audio_to_play();
    if (cue > 0) {
        audio_mixer_.play_sfx(cue, 1.0f, 255);
        scorecard_.clear_audio_to_play();
    }
}

// FUN_0101453f: the quit dialog's Yes. With exactly one other side left (FUN_0100c5b1) the quit is the end of the match: the game-over message names the
// quitter, whose row goes last on every results screen, and the results (with Leave) follow. With more sides left the original sends the drop message and
// exits; here the player leaves the same way as before (the network announces the departure to the others).
void Application::confirm_quit() {
    if (tutorial_active()) {
        exit_tutorial();
        return;
    }
    if (replay_mode_) {                                          // (a recording is not a match to leave: back to the list)
        leave_replay();
        return;
    }
    // A match that is held (a seat is missing, the countdown runs, this machine is on its way back) seals no turn, and no session plays in the lobby phases of a match that starts again after a BadRequest (the
    // catch-up screen is up): a Quit command would be lost and the player would stay. The player leaves for good instead (NetGame::leave: the key is let go of, the others are told when the link is up).
    if (match_held()) {      // (protocol 21: the countdown card has a Quit button, and the first turn is not sealed yet either)
        leave_game();
        return;
    }
    if (state_ == AppState::Playing && !sim_.is_match_over() && sim_.other_sides(local_player_id_) == 1) {
        sim::Command quit_command;
        quit_command.type = sim::CommandType::Quit;
        quit_command.issuer = local_player_id_;
        if (network_active()) {
            net_->submit(quit_command);                          // it reaches the simulation with the turn that carries it, on every machine alike
        } else {
            if (recorder_) recorder_->on_command(quit_command);
            sim_.apply_command(quit_command);
            check_match_over();
        }
        return;
    }
    leave_game();                                                // (a network game that the start menu led to: back to the menu)
}

} // namespace ants::app
