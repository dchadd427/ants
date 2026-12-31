// Application integration for 100% offline 3D Interactive Tutorial Mode.
// Keeps tutorial lifecycle, smooth camera glides, overlay pointer shielding,
// SFX feedback, and clean exit routing isolated from core Application files.

#include "ants_ai/bot.hpp"
#include "ants_app/application.hpp"
#include "ants_app/data_root.hpp"
#include "ants_app/tutorial_map_layout.hpp"
#include "ants_app/tutorial_mode.hpp"
#include "ants_app/tutorial_overlay_3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>

namespace ants::app {

namespace {

#if !defined(__EMSCRIPTEN__)
bool tutorial_launched_from_external_lobby() noexcept {
    const char* raw = std::getenv("ANTS_EXTERNAL_LOBBY");
    return raw != nullptr && raw[0] != '\0' && std::strcmp(raw, "0") != 0;
}
#endif

float ease_out_cubic(float t) noexcept {
    const float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

}  // namespace

std::string Application::resolve_tutorial_map_path() const {
    namespace fs = std::filesystem;
    const std::string rel(ants::tutorial_map::kMapRelativePath);
    std::vector<std::string> candidates;
    if (!config_.data_root.empty()) {
        candidates.push_back(config_.data_root + rel);
    }
    candidates.push_back(rel);
#if defined(__EMSCRIPTEN__)
    candidates.push_back("/" + rel);
#else
    const std::string prog = program_folder();
    if (!prog.empty()) {
        candidates.push_back(prog + rel);
        candidates.push_back(prog + "../" + rel);
        candidates.push_back(prog + "../../" + rel);
        candidates.push_back(prog + "../../../" + rel);
        candidates.push_back(prog + "../../../../" + rel);
    }
#endif
    for (const std::string& p : candidates) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) {
            return p;
        }
    }
    return candidates.empty() ? rel : candidates.front();
}

std::string Application::resolve_tutorial_187_map_path() const {
    namespace fs = std::filesystem;
    std::vector<std::string> candidates;
    if (!config_.maps_dir.empty()) {
        candidates.push_back(config_.maps_dir + "/TINY.LVL");
    }
    if (!config_.data_root.empty()) {
        candidates.push_back(config_.data_root + "assets/maps/TINY.LVL");
    }
    candidates.push_back("assets/maps/TINY.LVL");
#if defined(__EMSCRIPTEN__)
    candidates.push_back("/assets/maps/TINY.LVL");
#else
    const std::string prog = program_folder();
    if (!prog.empty()) {
        candidates.push_back(prog + "assets/maps/TINY.LVL");
        candidates.push_back(prog + "../assets/maps/TINY.LVL");
        candidates.push_back(prog + "../../assets/maps/TINY.LVL");
        candidates.push_back(prog + "../../../assets/maps/TINY.LVL");
        candidates.push_back(prog + "../../../../assets/maps/TINY.LVL");
    }
#endif
    for (const std::string& p : candidates) {
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) {
            return p;
        }
    }
    return candidates.empty() ? std::string("assets/maps/TINY.LVL") : candidates.front();
}

bool Application::tutorial_active() const noexcept {
    return tutorial_ != nullptr && tutorial_->is_active();
}

bool Application::tutorial_shields_point(int32_t x, int32_t y) const noexcept {
    return tutorial_active() && tutorial_overlay_ != nullptr && tutorial_overlay_->shields_point(x, y);
}

void Application::tutorial_cancel_camera_glide() noexcept {
    tutorial_cam_glide_.active = false;
}

void Application::tutorial_apply_camera_request(const TutorialCameraRequest& req) {
    if (!req.requested || !renderer_) return;
    ViewportCamera& cam = renderer_->camera();
    const LayoutRect view = layout_.view();
    const int64_t map_px_w = static_cast<int64_t>(current_level_.width()) * TILE_SIZE;
    const int64_t map_px_h = static_cast<int64_t>(current_level_.height()) * TILE_SIZE;
    const double vis_w = zoom::visible_exact(view.w, cam.zoom);
    const double vis_h = zoom::visible_exact(view.h, cam.zoom);
    const double focus_wx = static_cast<double>(req.target_tile_x) * static_cast<double>(TILE_SIZE);
    const double focus_wy = static_cast<double>(req.target_tile_y) * static_cast<double>(TILE_SIZE);
    const double dst_x = zoom::clamp_origin(focus_wx - vis_w * 0.5, cam.zoom, view.w, map_px_w, cam.centre_small_maps);
    const double dst_y = zoom::clamp_origin(focus_wy - vis_h * 0.5, cam.zoom, view.h, map_px_h, cam.centre_small_maps);

    if (req.snap || config_.headless) {
        tutorial_cam_glide_.active = false;
        cam.x = 0.0f;
        cam.y = 0.0f;
        cam.set_origin(dst_x, dst_y, current_level_.width(), current_level_.height());
        return;
    }

    tutorial_cam_glide_.active = true;
    tutorial_cam_glide_.start_x = (cam.zoom == zoom::kNormal && cam.overscroll_px == 0) ? static_cast<double>(cam.world_x) : static_cast<double>(cam.x);
    tutorial_cam_glide_.start_y = (cam.zoom == zoom::kNormal && cam.overscroll_px == 0) ? static_cast<double>(cam.world_y) : static_cast<double>(cam.y);
    tutorial_cam_glide_.target_x = dst_x;
    tutorial_cam_glide_.target_y = dst_y;
    tutorial_cam_glide_.elapsed_sec = 0.0f;
    tutorial_cam_glide_.duration_sec = 0.48f;
}

bool Application::start_tutorial() {
    stop_bots();
    config_.bots.clear();
    config_.alone = false;
    config_.game_mode = static_cast<uint8_t>(sim::GameMode::HighestScore);
    config_.teams = LocalTeams{};
    if (net_) {
        net_->leave();
        net_.reset();
    }
    replay_mode_ = false;
    recorder_.reset();
    if (menu_panel_ && menu_panel_->is_open()) menu_panel_->close();
    game_menu_open_ = false;
    game_menu_closing_ = false;
    scorecard_.hide();
    scorecard_vignette_.reset();
    opening_fly_in_.reset();
    menu_backdrop_3d_.deactivate(renderer_.get(), nullptr);
    if (renderer_) renderer_->clear_flyover_camera();

    apply_custom_team_colors(CustomTeamColors{}, false);
    const std::string map_path = resolve_tutorial_map_path();
    if (!load_match(map_path, 1337u, ants::tutorial_map::kRosterMask, /*fog=*/false, /*game_mode=*/0u)) {
        std::cerr << "[Application] Failed to load tutorial map: " << map_path << std::endl;
        return false;
    }

    // Ensure local seat is Green (0) with clear display names and zero online calls.
    local_player_id_ = ants::tutorial_map::kPlayerTeam;
    local_roster_ = ants::tutorial_map::kRosterMask;
    sim_.set_viewing_player_id(local_player_id_);
    hud_.set_game_mode(sim::GameMode::HighestScore);
    hud_.init(local_player_id_);
    hud_.set_roster_mask(ants::tutorial_map::kRosterMask);
    hud_.set_map_name("Interactive Tutorial");
    hud_.clear_selection();
    hud_.dismiss_match_start_modal();
    hud_.set_hud_3d_entrance_progress(1.0f);

    std::array<std::string, 4> names{};
    names[ants::tutorial_map::kPlayerTeam] = player_name_.empty() ? std::string("Player") : player_name_;
    names[ants::tutorial_map::kEnemyTeam] = "Training Red";
    names[ants::tutorial_map::kBlueTeam] = "Autopilot Blue";
    apply_team_names(names, ants::tutorial_map::kRosterMask);

    state_ = AppState::Playing;
    match_started_ = true;
    match_over_handled_ = false;
    local_match_reported_ = true;  // Never report tutorial runs to Web local-match stats.
    local_countdown_ms_ = -1;
    countdown_deadline_ms_ = -1.0;
    countdown_status_shown_ = -1;
    tick_accumulator_ = 0.0f;

    use_local_sink();
    if (renderer_) {
        renderer_->set_hud_team(local_player_id_);
        renderer_->set_lighting_preset_3d("day");
    }

    if (!tutorial_) tutorial_ = std::make_unique<TutorialDirector>();
    if (!tutorial_overlay_) tutorial_overlay_ = std::make_unique<TutorialOverlay3D>();
    tutorial_overlay_->reset();
    tutorial_->start(sim_, TutorialControlScheme::Authentic1998, &hotkeys_);
    if (renderer_) {
        renderer_->set_tutorial_beacons(&tutorial_->beacons());
    }

    // Apply initial camera snap & selection sync before the first frame renders.
    update_picture();
    if (tutorial_->take_clear_selection_request()) hud_.clear_selection();
    if (const uint32_t sel_id = tutorial_->take_auto_select_ant_id(); sel_id != 0u) hud_.select_ant(sel_id);
    tutorial_apply_camera_request(tutorial_->take_camera_request());

    // Switch from Start Menu intro music (or silence on --tutorial) straight into gameplay tracks, matching enter_match().
    if (background_stepping_) {
        pending_music_ = PendingMusic::InGame;
    } else {
        play_next_ingame_music();
    }
    apply_match_fullscreen(true);
    update_mouse_grab();
    refresh_transition_cursor();
    return true;
}

bool Application::start_tutorial_187_practice() {
    namespace fs = std::filesystem;
    const std::string map_path = resolve_tutorial_187_map_path();
    std::error_code ec;
    if (!fs::is_regular_file(map_path, ec)) {
        std::cerr << "[Application] 187 practice map not found: " << map_path << std::endl;
        return false;
    }

    constexpr uint8_t kPracticeRoster = 0x07u;  // Green human + Red Easy bot + Blue Easy bot
    const uint32_t seed = (config_.random_seed != 0u) ? config_.random_seed : 18701u;

    const auto prev_bots = config_.bots;
    const bool prev_alone = config_.alone;
    const auto prev_teams = config_.teams;
    const auto prev_colors = config_.custom_team_colors;
    const uint8_t prev_mode = config_.game_mode;
    const uint8_t prev_player = local_player_id_;
    const uint8_t prev_roster = local_roster_;

    config_.bots.clear();
    config_.bots.push_back(ai::BotSpec{1u, "standard", ai::Level::Easy, ai::Style::Random});
    config_.bots.push_back(ai::BotSpec{2u, "standard", ai::Level::Easy, ai::Style::Random});
    config_.alone = false;
    config_.teams = LocalTeams{};
    config_.game_mode = static_cast<uint8_t>(sim::GameMode::Kills187);
    local_player_id_ = 0u;
    local_roster_ = kPracticeRoster;

    apply_custom_team_colors(CustomTeamColors{}, false);
    if (!load_match(map_path, seed, kPracticeRoster, /*fog=*/false, static_cast<uint8_t>(sim::GameMode::Kills187))) {
        std::cerr << "[Application] Failed to load 187 practice map: " << map_path << std::endl;
        config_.bots = prev_bots;
        config_.alone = prev_alone;
        config_.teams = prev_teams;
        apply_custom_team_colors(prev_colors, false);
        config_.game_mode = prev_mode;
        local_player_id_ = prev_player;
        local_roster_ = prev_roster;
        return false;
    }

    stop_bots();
    if (renderer_) renderer_->set_tutorial_beacons(nullptr);
    if (tutorial_) tutorial_->stop();
    if (tutorial_overlay_) tutorial_overlay_->reset();
    tutorial_cam_glide_.active = false;
    if (menu_panel_ && menu_panel_->is_open()) menu_panel_->close();
    game_menu_open_ = false;
    game_menu_closing_ = false;

    std::array<std::string, 4> names = local_team_names();
    names[0] = player_name_.empty() ? std::string("Player") : player_name_;
    apply_team_names(names, kPracticeRoster);

    enter_match(/*rejoin=*/false);
    hud_.dismiss_match_start_modal();
    hud_.set_hud_3d_entrance_progress(1.0f);
    hud_.post_status("187 Practice vs Easy Bots — Most kills wins!", false);
    local_match_reported_ = true;  // Never report tutorial practice to Web local-match stats.
    recorder_.reset();
    live_stats_.start(sim_);       // Populate Scorecard Honors & Page-2 Match Stats for 187 practice.
    use_local_sink();
    start_local_bots(seed);
    apply_match_fullscreen(true);
    update_mouse_grab();
    refresh_transition_cursor();
    return true;
}

void Application::exit_tutorial() {
    if (renderer_) renderer_->set_tutorial_beacons(nullptr);
    if (tutorial_) tutorial_->stop();
    if (tutorial_overlay_) tutorial_overlay_->reset();
    tutorial_cam_glide_.active = false;
    hud_.clear_selection();

#if defined(__EMSCRIPTEN__)
    quit();
#else
    if (tutorial_launched_from_external_lobby()) {
        std::cerr << "[ANTS_EXIT_ACTION] back_to_lobby\n" << std::flush;
        is_running_ = false;
        return;
    }
    if (menu_enabled_) {
        return_to_start_menu(std::string());
        return;
    }
    is_running_ = false;
#endif
}

void Application::restart_tutorial_lesson() {
    if (!tutorial_active()) return;
    apply_custom_team_colors(CustomTeamColors{}, false);
    tutorial_->restart_lesson(sim_);
    if (tutorial_->take_clear_selection_request()) hud_.clear_selection();
    if (const uint32_t sel_id = tutorial_->take_auto_select_ant_id(); sel_id != 0u) hud_.select_ant(sel_id);
    tutorial_apply_camera_request(tutorial_->take_camera_request());
}

void Application::restart_tutorial() {
    if (!tutorial_active()) return;
    apply_custom_team_colors(CustomTeamColors{}, false);
    tutorial_->restart_tutorial(sim_);
    if (tutorial_overlay_) tutorial_overlay_->reset();
    if (tutorial_->take_clear_selection_request()) hud_.clear_selection();
    if (const uint32_t sel_id = tutorial_->take_auto_select_ant_id(); sel_id != 0u) hud_.select_ant(sel_id);
    tutorial_apply_camera_request(tutorial_->take_camera_request());
}

void Application::jump_to_tutorial_lesson(TutorialLessonId id) {
    if (!tutorial_active()) return;
    apply_custom_team_colors(CustomTeamColors{}, false);
    tutorial_->jump_to_lesson(sim_, id, false);
    if (tutorial_->take_clear_selection_request()) hud_.clear_selection();
    if (const uint32_t sel_id = tutorial_->take_auto_select_ant_id(); sel_id != 0u) hud_.select_ant(sel_id);
    tutorial_apply_camera_request(tutorial_->take_camera_request());
}

void Application::on_tutorial_sim_events(const std::vector<sim::AudioEvent>& audio_events,
                                         const std::vector<sim::NewsEvent>& news_events) {
    if (!tutorial_active()) return;
    tutorial_->observe_audio_events(audio_events);
    tutorial_->observe_news_events(news_events);
}

void Application::on_tutorial_tactical_ping(PingKind kind, float world_x, float world_y) {
    if (!tutorial_active()) return;
    tutorial_->notify_tactical_ping(kind, world_x, world_y);
}

void Application::update_tutorial(float dt) {
    if (!tutorial_active() || state_ != AppState::Playing) {
        if (renderer_) renderer_->set_tutorial_beacons(nullptr);
        return;
    }

    TutorialSelectionView sel{};
    sel.selected_ant_ids = hud_.get_selected_ant_ids();
    if (sel.selected_ant_ids.empty() && hud_.get_selected_ant_id() != 0u) {
        sel.selected_ant_ids.push_back(hud_.get_selected_ant_id());
    }
    sel.selected_base_team_id = hud_.get_selected_base_team_id();
    sel.is_multi_select = hud_.is_multi_select();
    sel.special_painting = hud_.is_special_painting();
    if (sel.special_painting) {
        sel.special_paint_shape = hud_.special_paint().shape();
        sel.special_paint_preview_count = static_cast<uint16_t>(
            std::min<size_t>(hud_.special_paint().preview_tiles().size(), 65535u));
    }
    for (const auto& job : hud_.special_queue().jobs()) {
        if (job.issuer != local_player_id_) continue;
        size_t job_tiles = job.pending_tiles.size();
        for (const auto& task : job.squad) {
            if (task.dispatched) ++job_tiles;
        }
        if (job_tiles > sel.special_queue_tile_count) {
            sel.special_queue_kind = job.kind;
            sel.special_queue_tile_count = static_cast<uint16_t>(std::min<size_t>(job_tiles, 65535u));
        }
    }

    tutorial_->update(sim_, sel, dt);

    if (tutorial_->take_clear_selection_request()) {
        hud_.clear_selection();
    }
    if (const uint32_t sel_id = tutorial_->take_auto_select_ant_id(); sel_id != 0u) {
        hud_.select_ant(sel_id);
    }
    tutorial_apply_camera_request(tutorial_->take_camera_request());

    if (!background_stepping_) {
        switch (tutorial_->take_pending_sfx()) {
            case TutorialSfx::StepComplete:
                audio_mixer_.play_sfx(kTutorialSoundStep, 0.90f, 230, false, 0);
                break;
            case TutorialSfx::LessonComplete:
                audio_mixer_.play_sfx(kTutorialSoundLesson, 0.95f, 245, false, 0);
                break;
            case TutorialSfx::TrackGraduated:
                audio_mixer_.play_sfx(kTutorialSoundGraduated, 0.95f, 250, false, 0);
                break;
            case TutorialSfx::ToastWarn:
                audio_mixer_.play_sfx(sim::SoundID::NavButtonClick, 0.85f, 200, false, 0);
                break;
            case TutorialSfx::CantGoLock:
                audio_mixer_.play_sfx(kTutorialSoundStep, 0.92f, 235, false, 0);
                break;
            case TutorialSfx::None:
                break;
        }
    } else {
        (void)tutorial_->take_pending_sfx();
    }

    // Smooth camera glide on lesson transitions (canceled immediately on manual pan/zoom).
    if (tutorial_cam_glide_.active && renderer_) {
        tutorial_cam_glide_.elapsed_sec += std::clamp(dt, 0.0f, 0.1f);
        const float u = std::clamp(tutorial_cam_glide_.elapsed_sec / std::max(0.05f, tutorial_cam_glide_.duration_sec), 0.0f, 1.0f);
        const float e = ease_out_cubic(u);
        const double ox = tutorial_cam_glide_.start_x + (tutorial_cam_glide_.target_x - tutorial_cam_glide_.start_x) * static_cast<double>(e);
        const double oy = tutorial_cam_glide_.start_y + (tutorial_cam_glide_.target_y - tutorial_cam_glide_.start_y) * static_cast<double>(e);
        renderer_->camera().set_origin(ox, oy, current_level_.width(), current_level_.height());
        if (u >= 1.0f) {
            tutorial_cam_glide_.active = false;
        }
    }

    if (renderer_) {
        renderer_->set_tutorial_beacons(&tutorial_->beacons());
    }
}

void Application::render_tutorial_overlay() {
    if (!tutorial_active() || !tutorial_overlay_ || !renderer_ || state_ != AppState::Playing) return;
    int32_t bottom_reserve_px = 0;
    const LayoutRect view = layout_.view();
    if (hud_.hud_3d().selection_visible()) {
        const auto& hl = hud_.hud_3d().layout();
        int32_t top_y = view.bottom();
        if (hl.selection_card.h > 0) top_y = std::min(top_y, hl.selection_card.y);
        if (hl.btn_hatch.h > 0) top_y = std::min(top_y, hl.btn_hatch.y);
        if (top_y < view.bottom()) {
            bottom_reserve_px = (view.bottom() - top_y) + 8;
        }
    }
    tutorial_overlay_->render(*renderer_, view, renderer_->camera(),
                              tutorial_->snapshot(), renderer_->animation_time_sec(),
                              bottom_reserve_px);
}

bool Application::handle_tutorial_mouse_motion(int32_t x, int32_t y) {
    if (!tutorial_active() || !tutorial_overlay_) return false;
    return tutorial_overlay_->on_mouse_move(x, y, tutorial_->snapshot());
}

bool Application::handle_tutorial_mouse_button(const SDL_MouseButtonEvent& button) {
    if (!tutorial_active() || !tutorial_overlay_) return false;
    const auto& snap = tutorial_->snapshot();
    if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        if (tutorial_overlay_->on_mouse_down(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y), button.button, snap)) {
            if (button.button == SDL_BUTTON_LEFT && !background_stepping_) {
                audio_mixer_.play_sfx(sim::SoundID::ButtonClick, 0.70f, 180, false, 0);
            }
            return true;
        }
        if (hud_.over_minimap(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y))) {
            tutorial_cancel_camera_glide();
        }
        return false;
    }
    if (button.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        const bool had_press = tutorial_overlay_->has_captured_press();
        const TutorialOverlayAction act = tutorial_overlay_->on_mouse_up(static_cast<int32_t>(button.x), static_cast<int32_t>(button.y), button.button, snap);
        switch (act.kind) {
            case TutorialOverlayActionKind::None:
                return had_press;
            case TutorialOverlayActionKind::FocusCamera:
                tutorial_->request_focus_camera();
                tutorial_apply_camera_request(tutorial_->take_camera_request());
                return true;
            case TutorialOverlayActionKind::RestartLesson:
            case TutorialOverlayActionKind::ResetSandbox:
                restart_tutorial_lesson();
                return true;
            case TutorialOverlayActionKind::RestartTutorial:
                restart_tutorial();
                return true;
            case TutorialOverlayActionKind::SkipLesson:
                tutorial_->skip_lesson(sim_);
                if (tutorial_->take_clear_selection_request()) hud_.clear_selection();
                if (const uint32_t sel_id = tutorial_->take_auto_select_ant_id(); sel_id != 0u) hud_.select_ant(sel_id);
                tutorial_apply_camera_request(tutorial_->take_camera_request());
                return true;
            case TutorialOverlayActionKind::JumpToLesson:
                jump_to_tutorial_lesson(act.target_lesson);
                return true;
            case TutorialOverlayActionKind::StartPractice187:
                start_tutorial_187_practice();
                return true;
            case TutorialOverlayActionKind::ExitTutorial:
                exit_tutorial();
                return true;
        }
        return had_press;
    }
    return false;
}

bool Application::handle_tutorial_escape() {
    if (!tutorial_active() || !tutorial_overlay_) return false;
    return tutorial_overlay_->on_escape();
}

}  // namespace ants::app
