// The picture of a frame in the application (application.hpp): the render of the match and of every screen, the music that goes with them, the loading screen and the quick help.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "ants_app/application.hpp"
#include "ants_app/build_label.hpp"
#include "ants_app/hud_3d.hpp"
#include "ants_app/latency_corner.hpp"
#include "ants_app/net_overlay.hpp"
#include "ants_app/page_layout.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/version.hpp"
#include "ants_app/screenshot.hpp"

namespace ants::app {

// The numbers grow on a small canvas in the browser only (a phone: the CSS-pixel density); a native window of any size keeps the original's digits
#if defined(__EMSCRIPTEN__)
static constexpr bool kPhoneDigits = true;
#else
static constexpr bool kPhoneDigits = false;
#endif

// The frame rate's plate and its graph of the last frame times (oldest on the left, newest on the right), drawn while Show FPS is on
template <size_t N>
static void draw_frame_graph(IRenderer& renderer, const CornerPlate& plate, int32_t spark_x, int32_t spark_y, int32_t spark_w, int32_t spark_h, const std::array<float, N>& history, size_t index) {
    // Dark translucent background plate + subtle border
    renderer.fill_rect(spark_x - 1, plate.top, spark_w + 2, plate.bottom - plate.top, ants::assets::ColorRGBA{0, 0, 0, 160});
    renderer.draw_rect(spark_x - 1, plate.top, spark_w + 2, plate.bottom - plate.top, ants::assets::ColorRGBA{80, 85, 90, 180});

    // 60 FPS reference guide line (16.67ms -> 5 pixels from bottom)
    const int32_t ref_line_y = spark_y + spark_h - 5;
    renderer.fill_rect(spark_x, ref_line_y, spark_w, 1, ants::assets::ColorRGBA{50, 80, 70, 150});

    // Render each frame history sample (oldest on left, newest on right)
    for (int32_t i = 0; i < spark_w; ++i) {
        const size_t sample_idx = (index + static_cast<size_t>(i)) % N;
        const float ft = history[sample_idx];

        // 33.3ms (30 FPS) is full box height (11px); 16.67ms (60 FPS) is ~5.5px
        int32_t bar_h = static_cast<int32_t>(std::round((ft / 33.333f) * static_cast<float>(spark_h)));
        bar_h = std::clamp(bar_h, 1, spark_h);
        const int32_t bar_y = spark_y + spark_h - bar_h;

        // Color coding based on frame pacing:
        // Green: <= 18.0ms (55-60+ FPS, solid)
        // Yellow: 18.1 - 25.0ms (40-55 FPS, minor drop)
        // Red: > 25.0ms (< 40 FPS, stutter spike)
        ants::assets::ColorRGBA bar_color;
        if (ft <= 18.0f) {
            bar_color = ants::assets::ColorRGBA{60, 230, 90, 220};
        } else if (ft <= 25.0f) {
            bar_color = ants::assets::ColorRGBA{240, 210, 50, 220};
        } else {
            bar_color = ants::assets::ColorRGBA{240, 60, 60, 240};
        }

        renderer.fill_rect(spark_x + i, bar_y, 1, bar_h, bar_color);
    }
}

void Application::render_frame() {
    renderer_->begin_frame();
    hud_.set_fullscreen_state(fullscreen_now());         // (the HUD's Fullscreen button shows the picture that leaves while the window is full screen)
    last_latency_layout_.reset();                        // (set again when this frame draws the network's readout)
    update_picture();
    renderer_->set_picture(picture_);                    // the screens are the picture (the whole canvas; a match of a smaller layout is centred in it)

    if (state_ == AppState::Loading) {
        render_loading_screen();
    } else if (state_ == AppState::QuickHelp) {
        render_quick_help_screen();
    } else if (state_ == AppState::StartMenu) {
        if (use_ui_3d()) {
            const bool live_bg = menu_backdrop_3d_.render(*renderer_, picture_.w, picture_.h);
            start_menu_3d_.render(*renderer_, picture_.w, picture_.h, start_menu_, live_bg);
            render_game_menu_panel();
        } else {
            render_start_menu(*renderer_, assets_, start_menu_);
        }
    } else if (state_ == AppState::OnlineLobbies) {
        const bool live_bg = menu_backdrop_3d_.render(*renderer_, picture_.w, picture_.h);
        online_lobbies_3d_.render(*renderer_, picture_.w, picture_.h, live_bg);
    } else if (state_ == AppState::MapSelect) {
        if (launch_sync_active()) {
            const bool live_bg = use_ui_3d() ? menu_backdrop_3d_.render(*renderer_, picture_.w, picture_.h) : false;
            launch_sync_3d_.render(*renderer_, assets_, picture_.w, picture_.h, live_bg);
        } else if (use_ui_3d()) {
            const bool live_bg = menu_backdrop_3d_.render(*renderer_, picture_.w, picture_.h);
            map_select_3d_.render(*renderer_, assets_, picture_.w, picture_.h, live_bg);
        } else {
            map_select_.render(*renderer_, assets_);
        }
    } else if (scorecard_.is_open()) {
        if (scorecard_.mode_3d()) {
            scorecard_.render(*renderer_, assets_);
        } else if (use_ui_3d() && scorecard_vignette_.active()) {
            sim::SimulationEngine& view = view_sim();
            const auto& world = shown_world();
            renderer_->set_hud_team(local_player_id_);
            renderer_->render_world(world, view.grid(), -1, {}, false, false, -1, -1, -1, tick_accumulator_);
            renderer_->fill_rect(0, 0, picture_.w, picture_.h,
                                 ants::assets::ColorRGBA{5, 8, 12, scorecard_vignette_.vignette_alpha()});
            renderer_->set_alpha_scale(236);
            scorecard_.render(*renderer_, assets_);
            renderer_->set_alpha_scale(255);
        } else {
            scorecard_.render(*renderer_, assets_);
        }
    } else if (catch_up_screen_active()) {
        render_catch_up_screen();
    } else if (potg_loading_active()) {
        // Mask the pre-clip turn-0 seek behind an opaque obsidian-and-gold loading veil
        // (zero world rendering while seeking; works identically on Desktop 3D and WebGL).
        render_potg_overlay();
    } else {
        sim::SimulationEngine& view = view_sim();            // (the engine that is shown: the predicted one in a match that predicts the player's own orders)
        const auto& world = shown_world();                   // (the shown engine's world; with the prediction on the other players' ants are the confirmed engine's: others_view.hpp)
        const bool want_3d_hud = renderer_->is_view_3d_active() && !hud_3d::classic_hud_env_override();
        if (want_3d_hud != hud_.modern_3d_hud() || layout_.full_bleed != want_3d_hud) {
            layout_ = want_3d_hud
                ? ScreenLayout::full_bleed_size(layout_.width, layout_.height)
                : ScreenLayout::with_size(layout_.width, layout_.height);
            renderer_->set_layout(layout_);
            hud_.set_modern_3d_hud(want_3d_hud);
            hud_.set_layout(layout_);
            enforce_zoom_limits();
        }
        if (!tutorial_active()) {
            const std::string& map_src = !config_.default_map_path.empty() ? config_.default_map_path : current_level_.description;
            if (!map_src.empty() && hud_.map_name() != hud_3d::format_map_name(map_src)) {
                hud_.set_map_name(map_src);
            }
        }
        sync_game_menu_settings();                           // (Ctrl+L flipped the health marks: remembered)
        renderer_->set_health_marks(hud_.ant_health(), hud_.ant_health().when == health::When::Off ? 1.0 : canvas_density().per_css, kPhoneDigits);
        renderer_->set_health_changes(menu_settings_.health_changes ? &health_changes_ : nullptr, static_cast<int64_t>(health_clock_ms_));
#if defined(__EMSCRIPTEN__)
        renderer_->set_web_gpu_timing_flags(menu_settings_.show_fps, true);
#endif
        renderer_->set_hud_team(local_player_id_);
        // Scope the close-up to one world pass so Watch and Skip preserve the viewer's zoom.
        const auto saved_camera = renderer_->camera();
        if (potg_active_ && !replay_jumping_) {
            const double turn = static_cast<double>(sim_.current_tick()) + static_cast<double>(tick_accumulator_) * MatchReport::kTurnsPerSecond;
            const AutoCamera::Point focus = potg_cam_focus_valid_
                ? potg_cam_focus_
                : potg_live_focus(watched_report_.play, world, turn, potg_overlay_.playback_speed);
            const auto banner = ui_3d::compute_potg_overlay_layout(picture_.w, picture_.h, false).banner;
            renderer_->camera() = potg_camera(saved_camera, focus, banner.bottom(),
                                              current_level_.width(), current_level_.height(), !renderer_->world_target_failed());
        }
        renderer_->render_world(world, view.grid(), static_cast<int32_t>(hud_.get_selected_ant_id()),
                                hud_.get_selected_ant_ids(), false, show_tile_grid_,
                                mouse_screen_x_, mouse_screen_y_,
                                hud_.get_selected_base_team_id(),
                                tick_accumulator_);
#if defined(__EMSCRIPTEN__)
        if (renderer_->renderer_3d() != nullptr) renderer_->renderer_3d()->begin_web_hud_gpu_pass();
#endif
        if (replay_mode_) sync_replay_dock_hud();
        {
            const double per_css = canvas_density().per_css;
            const double logical_w = static_cast<double>(renderer_->canvas_w());
            const int32_t css_w = (per_css > 0.0 && logical_w > 0.0)
                ? static_cast<int32_t>(std::lround(logical_w / per_css))
                : layout_.width;
            hud_.set_viewport_css_width(css_w);
        }
        if (potg_active_) renderer_->camera() = saved_camera;
        else hud_.render(*renderer_, assets_, world, renderer_->camera());
        render_tutorial_overlay();
        render_potg_overlay();
        render_net_overlay();
        render_game_menu_panel();                            // (the desktop's settings menu, over everything of the match)
    }

    // Frame rate counter and frametime sparkline in the bottom right hand corner of the canvas (the viewport: the version stands next to the counter in every layout):
    // the plate is the canvas's, not the picture's (a page is the picture's own corner: corner_area)
    const LayoutRect corner = corner_area();
    renderer_->set_picture(corner);
    const CornerPlate plate = CornerPlate::for_canvas(corner.w, corner.h);
    int fps_val = std::max(1, static_cast<int>(std::round(fps_display_value_)));
    std::string fps_text = std::to_string(fps_val) + " FPS";
    const bool show_fps = menu_settings_.show_fps;
    int32_t text_w = show_fps ? renderer_->get_text_width(fps_text, FontSize::Px12) : 0;
    int32_t text_h = renderer_->get_text_height(FontSize::Px12);
    constexpr int32_t spark_w = static_cast<int32_t>(SPARKLINE_SAMPLES);
    constexpr int32_t spark_h = FPS_OVERLAY_SPARK_H;
    const std::optional<int32_t> ping_limit = latency_limit_now();
    const int32_t widest_ping_w = renderer_->get_text_width(ping_text(LATENCY_SHOWN_MAX_MS), FontSize::Px12);
    std::string ver_text = ants::format_hud_build_label();
    int32_t ver_w = renderer_->get_text_width(ver_text, FontSize::Px12);
    const bool classic_match_strip = !layout_.full_bleed && state_ == AppState::Playing && !scorecard_.is_open();
    if (classic_match_strip && ver_text != ants::VERSION_STRING) {
        const int32_t left_bound = layout_.score_row_right();
        const int32_t candidate_x = show_fps
            ? CornerRow::of(plate, text_w, ver_w, spark_w, spark_h, text_h).version_x
            : (ping_limit ? (plate.right_edge - widest_ping_w - LATENCY_VERSION_GAP - ver_w) : (plate.right_edge - ver_w));
        if (candidate_x < left_bound) {
            ver_text = std::string(ants::VERSION_STRING);
            ver_w = renderer_->get_text_width(ver_text, FontSize::Px12);
        }
    }
    const CornerRow row = CornerRow::of(plate, text_w, ver_w, spark_w, spark_h, text_h);          // (the version, the sparkline and the frame rate: one row from the right edge)
    const int32_t text_x = row.fps_x;
    const int32_t spark_x = row.spark_x;
    const int32_t spark_y = row.spark_y;
    const int32_t text_y = row.text_y;
    if (show_fps) renderer_->draw_text(fps_text, text_x, text_y, {255, 255, 255, 255}, FontSize::Px12);

    // Version / build revision display (bottom-right next to FPS sparkline). With the frame rate off the version takes the right edge, and "ping NN ms" (when it is shown and fits) takes the frame rate's place beside it
    int32_t ver_x = row.version_x;
    bool ping_in_fps_place = false;
    if (!show_fps) {
        const CornerWithoutFps alone = CornerWithoutFps::of(plate, ver_w, widest_ping_w, LATENCY_VERSION_GAP, ping_limit);
        ver_x = alone.version_x;
        ping_in_fps_place = alone.ping_in_fps_place;
    }
    const bool show_build_plate = (layout_.full_bleed || use_ui_3d()) && ver_text != ants::VERSION_STRING;
    if (show_build_plate) {
        renderer_->fill_rect(ver_x - 5, plate.top, ver_w + 10, plate.bottom - plate.top, ants::assets::ColorRGBA{8, 12, 18, 178});
        renderer_->draw_rect(ver_x - 5, plate.top, ver_w + 10, plate.bottom - plate.top, ants::assets::ColorRGBA{96, 114, 130, 145});
    }
    renderer_->draw_text(ver_text, ver_x, text_y,
                         show_build_plate ? ants::assets::ColorRGBA{220, 230, 240, 242} : ants::assets::ColorRGBA{180, 190, 200, 220},
                         FontSize::Px12);
    if (show_fps) draw_frame_graph(*renderer_, plate, spark_x, spark_y, spark_w, spark_h, frametime_history_, frametime_index_);

    connections_hit_ = LayoutRect{};                         // (set again by the corner, in a match of a network game)
    render_latency_corner(ver_x, text_y, plate, ping_limit, ping_in_fps_place);
#if defined(__EMSCRIPTEN__)
    if (show_fps && renderer_->renderer_3d() != nullptr) {
        extern double ants_web_cpu_frame_ms() noexcept;
        const double cpu_ms = ants_web_cpu_frame_ms();
        const auto& gpu = renderer_->renderer_3d()->last_web_gpu_timings();
        const int scale_pct = static_cast<int>(std::lround(renderer_->renderer_3d()->web_dynamic_res_scale() * 100.0f));
        char gpu_buf[192];
        if (gpu.valid) {
            std::snprintf(gpu_buf, sizeof(gpu_buf),
                          "CPU %.1fms | GPU %.1fms (sh %.1f g %.1f m %.1f w %.1f v %.1f p %.1f h %.1f) %d%%",
                          cpu_ms, static_cast<double>(gpu.total_ms), static_cast<double>(gpu.shadow_ms),
                          static_cast<double>(gpu.ground_ms), static_cast<double>(gpu.models_ms),
                          static_cast<double>(gpu.water_ms), static_cast<double>(gpu.vfx_ms),
                          static_cast<double>(gpu.post_ms), static_cast<double>(gpu.hud_ms), scale_pct);
        } else {
            std::snprintf(gpu_buf, sizeof(gpu_buf), "CPU %.1fms | %d%%", cpu_ms, scale_pct);
        }
        const int32_t gw = renderer_->get_text_width(gpu_buf, FontSize::Px10);
        int32_t anchor_x = ver_x;
        if (ping_limit && !ping_in_fps_place && last_latency_layout_ && !last_latency_layout_->stacked) {
            anchor_x = std::min(anchor_x, last_latency_layout_->ping_x);
        }
        const int32_t gx = std::max<int32_t>(6, anchor_x - gw - 10);
        const int32_t gy = text_y + 1;
        renderer_->fill_rect(gx - 5, gy - 2, gw + 10, 14, {10, 14, 20, 175});
        renderer_->draw_text(gpu_buf, gx, gy, {180, 215, 255, 220}, FontSize::Px10);
    }
#endif
    render_connections();

    // Authentic Software Cursor (Matching Ants.exe 0x1026c5c / 0x1027e65): the pointer is the picture's
    renderer_->set_picture(picture_);
    render_touch_feedback();                                 // (the ring of a coming hold: over everything of the picture, under the pointer)
    render_gamepad_overlay();                                // (contextual glyph hints when a controller is driving input)
    CursorType cur = CursorType::Normal;
    if (state_ == AppState::Playing && !scorecard_.is_open() && !catch_up_screen_active() && !game_menu_open_) {         // (the catch-up screen has no map to point at, nor has a settings panel)
        if (potg_active_ || tutorial_shields_point(mouse_screen_x_, mouse_screen_y_)) {
            cur = CursorType::Normal;
        } else if (hud_.is_quick_ping_armed() || hud_.is_ping_wheel_active()) {
            cur = CursorType::Ping;
        } else {
            sim::SimulationEngine& view = view_sim();
            hud_.set_sim_query(&view);                           // (the cursor's special-target question is asked of the picture's own engine)
            cur = hud_.evaluate_cursor(mouse_screen_x_, mouse_screen_y_, shown_world(), view.grid(), renderer_->camera());
        }
    }
#if !defined(__EMSCRIPTEN__)
    // Read before drawing the software pointer when excluded. Hardware pointers
    // live outside GL, so bake the matching sprite only on an opted-in frame.
    const bool capture = screenshot_requests_ != 0;
    if (capture && !menu_settings_.include_cursor_in_screenshots) capture_screenshot();
#endif
    (void)sync_cursor_visibility(cur, true);
#if !defined(__EMSCRIPTEN__)
    if (capture && menu_settings_.include_cursor_in_screenshots) capture_screenshot();
    render_screenshot_toast();
#endif

#if defined(__EMSCRIPTEN__)
    if (renderer_->renderer_3d() != nullptr) renderer_->renderer_3d()->end_web_hud_gpu_pass_and_frame();
#endif
    const bool countdown_active = hud_.is_match_countdown_active();
    if (prev_countdown_active_ && !countdown_active) {
        // Countdown overlay just dismissed: synchronously flush all swapchain buffers so Windows DWM /
        // Print Screen / Snipping Tool can never surface a stale countdown frame minutes later.
        request_swapchain_refresh(3);
    }
    prev_countdown_active_ = countdown_active;
    if (swapchain_refresh_frames_ > 0) {
        renderer_->set_present_sync(true);
        --swapchain_refresh_frames_;
        ++swapchain_refresh_presents_;
    }
    renderer_->end_frame();
    felt_delay_.on_frame_end(frame_ms());                    // (an order whose effect is in this frame is felt now)
}

// FUN_0100e6ce: the intro (intro.mid, `play AntsMidi from 0 notify`) plays ONCE; its end (MM_MCINOTIFY) starts the random in-game pieces (update_music).
void Application::start_intro_music() {
    if (state_ == AppState::Playing) return;
    music_open_ = true;
    audio_mixer_.play_music(config_.data_root + "assets/audio/music/INTRO.mp3", false);
    if (config_.headless) {
        midi_player_.load_file(config_.midi_path);
        midi_player_.play(false);
    }
    if (music_held_) hold_music(true);                       // a window without the focus starts nothing audible
}

// End the playlist until the next explicit music start.
void Application::close_music() {
    music_open_ = false;
    audio_mixer_.stop_music();
    midi_player_.stop();
}

// FUN_0100e6da: a random in-game piece: rand() % 3, never the one that played last (the first pick is uniform: the stored index starts at 3)
void Application::play_next_ingame_music() {
    static const std::string IN_GAME_TRACKS[3] = {
        "ANTS2A",
        "ANTS2B",
        "ANTSFUN3"
    };

    int track = std::rand() % 3;
    if (track == last_music_track_) {
        track = (track + 1) % 3;
    }
    last_music_track_ = track;

    music_open_ = true;
    audio_mixer_.play_music(config_.data_root + "assets/audio/music/" + IN_GAME_TRACKS[track] + ".mp3", false);
    if (config_.headless) {
        midi_player_.load_file(config_.data_root + "assets/audio/midi/" + IN_GAME_TRACKS[track] + ".MID");
        midi_player_.play(false);
    }
    if (music_held_) hold_music(true);
}

// MM_MCINOTIFY (0x100e8cc): when the piece that plays has ended, the next random in-game piece starts, on the setup screen as well as in a match
void Application::update_music(float dt) {
    audio_mixer_.update_music(dt);
    midi_player_.update(dt);
    if (music_open_ && !music_held_ && !audio_mixer_.is_music_playing() && !midi_player_.is_playing()) {       // (a held piece has not ended: it is paused)
        play_next_ingame_music();
    }
}

void Application::set_app_active(bool active) {
    // Multi-window sessions can opt in to hearing only the focused game.
    if (!config_.audio_follows_focus) return;
    audio_mixer_.set_sound_volume(active ? hud_.get_sound_volume() : 0);
    hold_music(!active);
}

void Application::hold_music(bool hold) {
    music_held_ = hold;
    if (hold) {
        audio_mixer_.pause_music();
        midi_player_.pause();
    } else {
        audio_mixer_.resume_music();
        midi_player_.resume();
    }
}

void Application::render_loading_screen() {
    draw_loading_screen(*renderer_, assets_, wide_pages(), static_cast<int32_t>(intro_ticks_));       // (page_layout.hpp: the original's page, or the wide one)
}

void Application::render_quick_help_screen() {
    // qh_screen and the START button animations qh_start1 / qh_start2 (hover) / qh_start3 (pressed): the original's page, or the wide one (page_layout.hpp)
    draw_quick_help_screen(*renderer_, assets_, wide_pages(), quick_help_start_.pressed() ? QuickHelpStart::Pressed : (quick_help_start_.hovered() ? QuickHelpStart::Hover : QuickHelpStart::Up));
}

void Application::seed_pointer_from_window_mouse(bool has_mouse_focus, int global_x, int global_y, int win_x, int win_y) {
    if (window_ == nullptr) return;
    int mx = 0;
    int my = 0;
    if (has_mouse_focus) {
        float mxf = 0.0f;
        float myf = 0.0f;
        SDL_GetMouseState(&mxf, &myf);
        mx = static_cast<int>(mxf);
        my = static_cast<int>(myf);
    } else {
        mx = global_x - win_x;
        my = global_y - win_y;
    }
    float lx = static_cast<float>(mx);
    float ly = static_cast<float>(my);
    if (renderer_) {
        renderer_->window_to_logical(static_cast<float>(mx), static_cast<float>(my), lx, ly);
    }
    update_picture();
    mouse_screen_x_ = std::clamp(static_cast<int32_t>(std::floor(lx)) - picture_.x, 0, std::max(0, picture_.w - 1));
    mouse_screen_y_ = std::clamp(static_cast<int32_t>(std::floor(ly)) - picture_.y, 0, std::max(0, picture_.h - 1));
    if (menu_panel_ && menu_panel_->is_open()) {
        menu_panel_->set_picture(picture_.w, picture_.h, renderer_ ? renderer_->output_scale() : 1.0);
        menu_panel_->on_mouse_move(mouse_screen_x_, mouse_screen_y_);
    } else if (state_ == AppState::StartMenu && use_ui_3d()) {
        start_menu_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h, start_menu_);
    } else if (state_ == AppState::OnlineLobbies) {
        online_lobbies_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h);
    } else if (state_ == AppState::MapSelect && use_ui_3d()) {
        if (launch_sync_active()) {
            launch_sync_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h);
        } else {
            map_select_3d_.on_mouse_move(mouse_screen_x_, mouse_screen_y_, picture_.w, picture_.h);
        }
    } else if (scorecard_.is_open()) {
        scorecard_.handle_mouse_motion(mouse_screen_x_, mouse_screen_y_);
    }
}

#if !defined(__EMSCRIPTEN__)
void Application::capture_screenshot() {
    --screenshot_requests_;
    // Bound the memory occupied by full-resolution frames during rapid presses.
    if (screenshot_writes_.size() >= 3) {
        screenshot_toast_ = "Screenshot busy";
        screenshot_toast_until_ = sdl::ticks_ms() + 2500u;
        return;
    }
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
    const auto* root = _wgetenv(L"USERPROFILE");
#else
    localtime_r(&now, &local);
    const auto* root = std::getenv("HOME");
#endif
    const std::filesystem::path home = root ? std::filesystem::path(root) : std::filesystem::path{};
    // Only the readback needs the GL context. Compress and write owned pixels off the render thread.
    screenshot_writes_.push_back(std::async(std::launch::async, save_live_screenshot,
        renderer_->read_screenshot(), local, home, std::filesystem::u8path(ConfigStore::default_folder()),
        std::filesystem::u8path(menu_settings_.screenshot_dir)));
}

void Application::render_screenshot_toast() {
    const uint32_t now = sdl::ticks_ms();
    while (!screenshot_writes_.empty() &&
           screenshot_writes_.front().wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        screenshot_toast_ = screenshot_writes_.front().get();
        screenshot_writes_.pop_front();
        screenshot_toast_until_ = now + 2500u;
    }
    if (screenshot_toast_.empty() || static_cast<int32_t>(now - screenshot_toast_until_) >= 0) return;
    // Preserve the filename on narrow screens even for deeply nested folders.
    std::string label = screenshot_toast_;
    const auto slash = label.rfind('/');
    if (slash != std::string::npos && renderer_->get_text_width(label, FontSize::Px12) > picture_.w - 16) {
        const auto parent = label.rfind('/', slash - 1);
        if (parent != std::string::npos) label = "Screenshot saved to ..." + label.substr(parent);
        if (renderer_->get_text_width(label, FontSize::Px12) > picture_.w - 16) {
            label = "Saved " + screenshot_toast_.substr(slash + 1);
        }
    }
    const int32_t width = renderer_->get_text_width(label, FontSize::Px12);
    const int32_t x = (picture_.w - width) / 2;
    renderer_->fill_rect(x - 8, 24, width + 16, 24, {10, 14, 20, 220});
    renderer_->draw_text(label, x, 29, {255, 255, 255, 255}, FontSize::Px12);
}
#endif

CursorVisibilityPlan Application::sync_cursor_visibility(CursorType desired_cursor, bool render_pass) {
    const bool uses_hw = renderer_ != nullptr && renderer_->uses_hardware_cursor_3d();
    bool has_mouse_focus = false;
    bool global_inside = false;
    int gx = 0;
    int gy = 0;
    int wx = 0;
    int wy = 0;
    int ww = 0;
    int wh = 0;
#if !defined(__EMSCRIPTEN__)
    if (!config_.headless && window_ != nullptr) {
        const char* drv = SDL_GetCurrentVideoDriver();
        const bool dummy_drv = (drv != nullptr && std::strcmp(drv, "dummy") == 0);
        has_mouse_focus = !dummy_drv && (SDL_GetMouseFocus() == window_);
        if (!dummy_drv && window_focused_ && pointer_outside_ && !pointer_left_explicitly_ && !touch_pointer_lifted_) {
            float gxf = 0.0f, gyf = 0.0f;
            SDL_GetWindowPosition(window_, &wx, &wy);
            SDL_GetWindowSize(window_, &ww, &wh);
            SDL_GetGlobalMouseState(&gxf, &gyf);
            gx = static_cast<int>(gxf);
            gy = static_cast<int>(gyf);
            global_inside = point_inside_window_rect(gx, gy, wx, wy, ww, wh);
        }
    }
#endif
    CursorVisibilityInputs in{};
    in.headless = config_.headless;
    in.window_focused = window_focused_;
    in.pointer_outside = pointer_outside_ && !controller_cursor_active();
    in.pointer_left_explicitly = pointer_left_explicitly_;
    in.touch_pointer_lifted = touch_pointer_lifted_;
    in.has_sdl_mouse_focus = has_mouse_focus;
    in.global_mouse_inside_window = global_inside;
    in.uses_hardware_cursor_3d = uses_hw && !controller_cursor_active();
    in.sdl_cursor_visible = config_.headless ? true : SDL_CursorVisible();
#if !defined(__EMSCRIPTEN__)
    in.bake_software_cursor = render_pass && screenshot_requests_ != 0 && menu_settings_.include_cursor_in_screenshots;
#endif
    in.desired_cursor = desired_cursor;

    const CursorVisibilityPlan plan = compute_cursor_visibility_plan(in);
    if (plan.reconcile_pointer_inside) {
        pointer_outside_ = false;
        pointer_left_explicitly_ = false;
        seed_pointer_from_window_mouse(has_mouse_focus, gx, gy, wx, wy);
    }
    if (plan.call_sdl_show_cursor) {
        SDL_ShowCursor();
    } else if (plan.call_sdl_hide_cursor) {
        SDL_HideCursor();
    }
    if (renderer_ != nullptr) {
        if (plan.restore_default_os_cursor) {
            renderer_->restore_default_cursor();
        }
        if (plan.apply_hardware_cursor_3d) {
            renderer_->apply_hardware_cursor_3d(plan.cursor_type);
        }
        if (render_pass && plan.draw_software_cursor) {
            renderer_->render_software_cursor(plan.cursor_type,
                                              mouse_screen_x_,
                                              mouse_screen_y_,
                                              static_cast<uint32_t>(sim_.current_tick()), in.bake_software_cursor);
        }
    }
    return plan;
}

void Application::refresh_transition_cursor() {
    if (!touch_pointer_lifted_) {
        pointer_left_explicitly_ = false;
    }
    if (renderer_ != nullptr) {
        renderer_->invalidate_hardware_cursor_cache();
    }
    if (!config_.headless) {
        (void)sync_cursor_visibility(CursorType::Normal, false);
    }
}

// The pointer is one global in the original (GetCursorPos): every screen's events record it, and the next screen replays it into its buttons
void Application::note_pointer(int32_t x, int32_t y) {
    mouse_screen_x_ = x;
    mouse_screen_y_ = y;
    mouse_has_moved_ = true;
    pointer_outside_ = false;
    pointer_left_explicitly_ = false;
}
// The START! button of the quick help is the original's button class: the press captures it (qh_start3 carries no sound), the release runs the callback
// (FUN_01014802: the window closes and the setup screen is created) while the capture is still there, leaving cancels it for good
void Application::quick_help_move(int32_t x, int32_t y) {
    note_pointer(x, y);
    quick_help_start_.on_move(x, y);
}
void Application::quick_help_press(int32_t x, int32_t y) {
    note_pointer(x, y);
    quick_help_start_.on_press(x, y);
}
void Application::quick_help_release(int32_t x, int32_t y) {
    note_pointer(x, y);
    if (quick_help_start_.on_release(x, y)) close_quick_help(true);
}

// The quick help is over. Its button is let go of (a key can close the window while the button is held: nothing stays pressed in a window that is gone), and the setup
// screen takes over with fresh buttons: a release of a press that began on the quick help finds no pressed button there and does nothing. A click that closed the window may
// be the first of a double click (see closing_click_pending()).
void Application::close_quick_help(bool by_click) {
    quick_help_start_.reset();
    enter_map_select();
    closing_click_pending_ = by_click && joined_a_room();
    closing_click_ms_ = ants::app::sdl::ticks_ms();
}

// A left press on the setup screen. After a click closed the quick help of a machine that joined a room, a press that continues that click is not for the screen: the second
// click of a double click on START!, which SDL counts (`clicks` above 1) or which comes within SDL's double-click time of the click that closed the quick help (a press that was
// queued before that click was handled has a time before it, which counts as within). The first press that does neither begins a new click and ends the rule.
bool Application::swallow_closing_click(uint8_t clicks, uint32_t timestamp_ms) {
    if (!closing_click_pending_) return false;
    const bool within = static_cast<int32_t>(timestamp_ms - closing_click_ms_) <= static_cast<int32_t>(kDoubleClickMs);
    if (clicks > 1 || within) return true;
    closing_click_pending_ = false;
    return false;
}

// The setup screen's left press: the rest of the click that closed the quick help of a joined room, or of the click that left the start menu (both rules are asked: each ends by itself)
bool Application::swallow_the_rest_of_a_click(uint8_t clicks, uint32_t timestamp_ms) {
    const bool closing = swallow_closing_click(clicks, timestamp_ms);
    const bool gesture = swallow_menu_gesture(clicks, timestamp_ms);
    return closing || gesture;
}

// FUN_010147c2: Enter (0x18), Esc (0x1a), C (0x43), X (0x58), c (0x63) and x (0x78) run the same callback; M and m open the More Help dialog (not built); no other key does anything
void Application::quick_help_key(SDL_Keycode sym) {
    if (state_ != AppState::QuickHelp) return;
    if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_ESCAPE || sym == SDLK_C || sym == SDLK_X) close_quick_help(false);
}

void Application::play_startup_sound() {
    // Authentic game start sound: picks one of 6 random voice clips (Sound IDs 7..12)
    // rndm6.wav (7), rndm5.wav (8), rndm4.wav (9), rndm3.wav (10), rndm2.wav (11), rndm1.wav (12)
    // Includes "We love this game!", "Spike and I are buds", etc.
    uint32_t s_id = 7 + static_cast<uint32_t>(std::rand() % 6);
    audio_mixer_.play_sfx(s_id, 1.0f, 255);
}

void Application::set_local_player(uint8_t team_id) {
    if (team_id >= 4) return;
    local_player_id_ = team_id;
    sim_.set_viewing_player_id(local_player_id_);
    map_select_.set_player_team(local_player_id_);
    hud_.set_game_mode(sim_.game_mode());
    hud_.init(local_player_id_);
    hud_.clear_selection();
    if (renderer_) {
        renderer_->set_hud_team(local_player_id_);
        show_start_view();
    }
}

} // namespace ants::app
