// Regression tests for GitHub Issue #471 (`fix(input,ui): intermittent invisible mouse cursor across menus and matches`):
// authoritative cursor visibility synchronization (`cursor_visibility.hpp`), startup hidden-cursor race recovery,
// spurious SDL_WINDOWEVENT_LEAVE recovery vs genuine leave/touch lift/blur, Win32 HCURSOR cache invalidation & redraw,
// hardware vs software 3D cursor fallback, and sequential multi-match lifecycle (`Match 1 -> MapSelect -> Match 2`).

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "ants_app/application.hpp"
#include "ants_app/cursor_visibility.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_app/render_backend.hpp"
#include "pointer_model_fixtures.hpp"

void test_cursor_visibility_471() {
    g_group = "cursor visibility #471";
    std::printf("[pointer] Issue #471: authoritative cursor visibility sync across startup, menus, multi-match transitions, and focus/enter/leave\n");

    const auto sdl_cursor_is_visible = []() noexcept -> bool {
        return SDL_ShowCursor(SDL_QUERY) == SDL_ENABLE;
    };

    // 1. Pure window rect hit-test & policy truth table
    check(point_inside_window_rect(100, 200, 100, 200, 960, 540), "top-left pixel is inside window rect");
    check(point_inside_window_rect(1059, 739, 100, 200, 960, 540), "bottom-right pixel is inside window rect");
    check(!point_inside_window_rect(99, 200, 100, 200, 960, 540), "x - 1 is outside window rect");
    check(!point_inside_window_rect(1060, 200, 100, 200, 960, 540), "x + w is outside window rect");
    check(!point_inside_window_rect(100, 199, 100, 200, 960, 540), "y - 1 is outside window rect");
    check(!point_inside_window_rect(100, 740, 100, 200, 960, 540), "y + h is outside window rect");
    check(!point_inside_window_rect(0, 0, 0, 0, 0, 540), "zero-width window rect never matches");

    {
        // Startup hidden-cursor race recovery with 3D hardware cursors active
        CursorVisibilityInputs in{};
        in.headless = false;
        in.window_focused = true;
        in.pointer_outside = false;
        in.uses_hardware_cursor_3d = true;
        in.sdl_cursor_visible = false;
        in.desired_cursor = CursorType::Normal;
        const CursorVisibilityPlan p = compute_cursor_visibility_plan(in);
        check(!p.reconcile_pointer_inside && !p.pointer_outside_after, "already-inside pointer stays inside");
        check(p.want_sdl_cursor_visible && p.call_sdl_show_cursor && !p.call_sdl_hide_cursor,
              "startup hidden OS cursor is immediately re-shown when 3D hardware cursor is active");
        check(p.apply_hardware_cursor_3d && !p.restore_default_os_cursor && !p.draw_software_cursor,
              "3D hardware cursor is applied without redundant software cursor draw");
    }
    {
        // Stale startup/focus-gain pointer_outside recovery via SDL mouse focus OR global rect check
        for (int via_global = 0; via_global < 2; ++via_global) {
            CursorVisibilityInputs in{};
            in.headless = false;
            in.window_focused = true;
            in.pointer_outside = true;
            in.pointer_left_explicitly = false;
            in.has_sdl_mouse_focus = (via_global == 0);
            in.global_mouse_inside_window = (via_global == 1);
            in.uses_hardware_cursor_3d = true;
            in.sdl_cursor_visible = false;
            const CursorVisibilityPlan p = compute_cursor_visibility_plan(in);
            check(p.reconcile_pointer_inside && !p.pointer_outside_after,
                  "stale pointer_outside reconciles inside when mouse sits over focused window");
            check(p.call_sdl_show_cursor && p.apply_hardware_cursor_3d && !p.restore_default_os_cursor,
                  "reconciled menu pointer immediately shows and binds 3D hardware cursor");
        }
    }
    {
        // Spurious SDL_WINDOWEVENT_LEAVE recovery vs genuine leave, lifted touch finger, and unfocused window
        CursorVisibilityInputs spurious_leave{};
        spurious_leave.window_focused = true;
        spurious_leave.pointer_outside = true;
        spurious_leave.pointer_left_explicitly = true;
        spurious_leave.touch_pointer_lifted = false;
        spurious_leave.has_sdl_mouse_focus = true;
        spurious_leave.global_mouse_inside_window = true;
        spurious_leave.uses_hardware_cursor_3d = true;
        spurious_leave.sdl_cursor_visible = true;
        const CursorVisibilityPlan psp = compute_cursor_visibility_plan(spurious_leave);
        check(psp.reconcile_pointer_inside && !psp.pointer_outside_after && psp.apply_hardware_cursor_3d,
              "spurious LEAVE latch reconciles inside immediately when focused window still owns SDL mouse focus");

        CursorVisibilityInputs left{};
        left.window_focused = true;
        left.pointer_outside = true;
        left.pointer_left_explicitly = true;
        left.has_sdl_mouse_focus = false;
        left.global_mouse_inside_window = true;
        left.uses_hardware_cursor_3d = false;
        left.sdl_cursor_visible = false;
        const CursorVisibilityPlan pl = compute_cursor_visibility_plan(left);
        check(!pl.reconcile_pointer_inside && pl.pointer_outside_after,
              "genuine LEAVE without SDL mouse focus keeps pointer_outside true until next motion/enter");
        check(pl.want_sdl_cursor_visible && pl.call_sdl_show_cursor && pl.restore_default_os_cursor && !pl.draw_software_cursor,
              "outside window restores visible default OS cursor and suppresses software cursor");

        CursorVisibilityInputs lifted_touch = spurious_leave;
        lifted_touch.touch_pointer_lifted = true;
        lifted_touch.uses_hardware_cursor_3d = false;
        lifted_touch.sdl_cursor_visible = false;
        const CursorVisibilityPlan pt = compute_cursor_visibility_plan(lifted_touch);
        check(!pt.reconcile_pointer_inside && pt.pointer_outside_after && pt.want_sdl_cursor_visible,
              "lifted touchscreen finger keeps pointer_outside true even if desktop window holds focus");

        CursorVisibilityInputs blurred = spurious_leave;
        blurred.window_focused = false;
        blurred.pointer_left_explicitly = false;
        blurred.uses_hardware_cursor_3d = false;
        blurred.sdl_cursor_visible = false;
        const CursorVisibilityPlan pb = compute_cursor_visibility_plan(blurred);
        check(!pb.reconcile_pointer_inside && pb.pointer_outside_after && pb.want_sdl_cursor_visible && pb.call_sdl_show_cursor,
              "unfocused window never hides OS cursor or claims pointer inside even if SDL mouse focus lingers");
    }
    {
        // Software 3D cursor fallback + headless parity
        CursorVisibilityInputs sw{};
        sw.window_focused = true;
        sw.pointer_outside = true;
        sw.pointer_left_explicitly = false;
        sw.global_mouse_inside_window = true;
        sw.uses_hardware_cursor_3d = false;
        sw.sdl_cursor_visible = true;
        sw.desired_cursor = CursorType::Select;
        const CursorVisibilityPlan ps = compute_cursor_visibility_plan(sw);
        check(ps.reconcile_pointer_inside && !ps.pointer_outside_after,
              "software fallback reconciles stale pointer_outside inside window");
        check(!ps.want_sdl_cursor_visible && ps.call_sdl_hide_cursor && ps.restore_default_os_cursor && ps.draw_software_cursor,
              "software fallback hides OS arrow and draws crisp software 3D cursor");
        check(ps.cursor_type == CursorType::Select, "cursor type propagates cleanly through plan");

        CursorVisibilityInputs hl{};
        hl.headless = true;
        hl.pointer_outside = false;
        hl.sdl_cursor_visible = false;
        const CursorVisibilityPlan ph = compute_cursor_visibility_plan(hl);
        check(!ph.call_sdl_show_cursor && !ph.call_sdl_hide_cursor && !ph.apply_hardware_cursor_3d && ph.draw_software_cursor,
              "headless run performs zero SDL OS cursor mutations while drawing software cursor");
    }

    // 2. Live hidden-window OpenGL 3.3 Core 3D hardware & software cursor verification
    const char* env_drv = std::getenv("SDL_VIDEODRIVER");
    const bool env_is_dummy = (env_drv != nullptr && std::strcmp(env_drv, "dummy") == 0);
    if (!env_is_dummy) {
        const char* env_models = std::getenv("ANTS_MODELS_DIR");
        const std::string models_dir =
            ants::app::render3d::discover_models_3d_dir({}, env_models != nullptr ? std::string(env_models) : std::string());
        ants::assets::AssetArchive archive;
        if (archive.load_metadata_file("assets/metadata/anim_meta.bin") && SDL_Init(SDL_INIT_VIDEO) == 0) {
            Gl2dBackend::configure_gl_attributes();
            const Uint32 wflags = SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI;
            SDL_Window* win = SDL_CreateWindow("ants_cursor_471_hidden",
                                               SDL_WINDOWPOS_UNDEFINED,
                                               SDL_WINDOWPOS_UNDEFINED,
                                               960,
                                               540,
                                               wflags);
            if (win != nullptr) {
                Renderer renderer;
                renderer.set_hardware_cursor_enabled(true);
                if (renderer.init(win, archive, BackendKind::Gl2d)) {
                    renderer.set_canvas_size(960, 540);
                    std::string err3d;
                    if (renderer.enable_view_3d(models_dir, &err3d)) {
                        check(renderer.uses_hardware_cursor_3d(),
                              "OpenGL 3D: 3D hardware cursors load from assets/ui_3d/cursors/");
                        SDL_ShowCursor(SDL_DISABLE);
                        check(!sdl_cursor_is_visible(), "OpenGL 3D: simulated startup hidden cursor");
                        const CursorType types[4] = {
                            CursorType::Normal, CursorType::Select, CursorType::Move, CursorType::Attack
                        };
                        for (CursorType ct : types) {
                            SDL_ShowCursor(SDL_DISABLE);
                            renderer.apply_hardware_cursor_3d(ct);
                            check(sdl_cursor_is_visible(),
                                  "OpenGL 3D: apply_hardware_cursor_3d restores SDL_ShowCursor(SDL_ENABLE)");
                            check(renderer.applied_hardware_cursor_3d() == static_cast<int32_t>(ct),
                                  "OpenGL 3D: active 3D hardware cursor index bound");
                        }

                        // Verify cache invalidation & external SDL cursor reset recovery across transitions
                        renderer.invalidate_hardware_cursor_cache();
                        check(renderer.applied_hardware_cursor_3d() == -1,
                              "OpenGL 3D: invalidate_hardware_cursor_cache resets cached index");
                        SDL_SetCursor(SDL_GetDefaultCursor());
                        renderer.apply_hardware_cursor_3d(CursorType::Normal);
                        check(sdl_cursor_is_visible() && renderer.applied_hardware_cursor_3d() == 0 &&
                                  SDL_GetCursor() != SDL_GetDefaultCursor(),
                              "OpenGL 3D: apply_hardware_cursor_3d forces HCURSOR re-bind after cache invalidation");

                        // Verify cursor-size reload while hidden recovers cleanly
                        SDL_ShowCursor(SDL_DISABLE);
                        renderer.set_cursor_size_3d(65);
                        renderer.apply_hardware_cursor_3d(CursorType::Normal);
                        check(sdl_cursor_is_visible() && renderer.applied_hardware_cursor_3d() == 0,
                              "OpenGL 3D: resized 3D hardware cursor stays visible");

                        // Verify live fallback to software 3D cursor and back to hardware 3D cursor
                        renderer.set_hardware_cursor_enabled(false);
                        check(!renderer.uses_hardware_cursor_3d() && renderer.applied_hardware_cursor_3d() == -1,
                              "OpenGL 3D: disabling hardware cursor switches cleanly to software fallback");
                        const uint64_t sw0 = renderer.software_cursor_draws();
                        renderer.begin_frame();
                        renderer.render_software_cursor(CursorType::Normal, 480, 270, 0u);
                        renderer.end_frame();
                        check(renderer.software_cursor_draws() == sw0 + 1u,
                              "OpenGL 3D: software 3D cursor renders cleanly");

                        renderer.set_hardware_cursor_enabled(true);
                        check(renderer.uses_hardware_cursor_3d(),
                              "OpenGL 3D: re-enabling hardware cursor reloads 3D hardware cursors");
                        renderer.restore_default_cursor();
                        SDL_ShowCursor(SDL_ENABLE);
                    }
                    renderer.shutdown();
                }
                SDL_DestroyWindow(win);
            }
            SDL_Quit();
        }
    }

    // 3. End-to-end Application lifecycle across StartMenu, Options (GameMenu), MapSelect, Game 1 -> MapSelect -> Game 2
    {
        std::error_code ec;
        const std::filesystem::path tmp_settings =
            std::filesystem::temp_directory_path(ec) / "ants_cursor_471_test_settings.ini";
        std::filesystem::remove(tmp_settings, ec);
        const std::string small_map = std::filesystem::exists("assets/maps/SMALL.LVL", ec)
                                          ? std::string("assets/maps/SMALL.LVL")
                                          : std::string("Original-Ants/Maps/SMALL.LVL");

        SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
        SDL_SetHint(SDL_HINT_AUDIODRIVER, "dummy");
        Application app;
        ApplicationConfig cfg;
        cfg.headless = false;
        cfg.start_menu = true;
        cfg.start_in_map_select = true;
        cfg.skip_intro = true;
        cfg.settings_path = tmp_settings.string();
        cfg.has_window_size = true;
        cfg.window_w = 960;
        cfg.window_h = 540;
        cfg.aspect = Aspect::Wide16x9;
        cfg.aspect_given = true;

        const bool inited = app.init(cfg);
        check(inited, "Application initializes cleanly on StartMenu under dummy video driver");
        if (inited) {
            check(app.state() == AppState::StartMenu, "Application boots into StartMenu");
            SDL_WindowEvent enter_we{};
            enter_we.type = SDL_WINDOWEVENT;
            enter_we.event = SDL_WINDOWEVENT_ENTER;
            app.handle_window_event(enter_we);

            SDL_Event motion_ev{};
            motion_ev.type = SDL_MOUSEMOTION;
            motion_ev.motion.x = 420;
            motion_ev.motion.y = 260;
            SDL_PushEvent(&motion_ev);

            SDL_ShowCursor(SDL_ENABLE);
            const uint64_t draws_before_start = app.renderer().software_cursor_draws();
            app.run_frame_with_delta(0.016f);
            check(!app.pointer_outside(), "StartMenu keeps pointer active inside window");
            check(!sdl_cursor_is_visible(), "StartMenu hides OS cursor when software cursor fallback is active");
            check(app.renderer().software_cursor_draws() > draws_before_start,
                  "StartMenu renders software cursor on frame 1");

            // Transition to MapSelect and verify cursor reconciliation
            const uint64_t draws_before_map_select = app.renderer().software_cursor_draws();
            app.return_to_map_select();
            check(app.state() == AppState::MapSelect, "Transitions cleanly to MapSelect");
            SDL_ShowCursor(SDL_ENABLE);
            app.run_frame_with_delta(0.016f);
            check(!sdl_cursor_is_visible() && app.renderer().software_cursor_draws() > draws_before_map_select,
                  "MapSelect reconciles cursor visibility and renders cursor cleanly");

            // Start Match 1 -> Playing + in-game Options menu + Leave/Enter + Focus Lost/Gained -> MapSelect -> Match 2
            const bool started = app.start_game(small_map);
            check(started && app.state() == AppState::Playing, "Starts Playing match 1 from MapSelect");
            if (started) {
                const uint64_t draws_before_play = app.renderer().software_cursor_draws();
                SDL_ShowCursor(SDL_ENABLE);
                app.run_frame_with_delta(0.016f);
                check(!sdl_cursor_is_visible() && app.renderer().software_cursor_draws() > draws_before_play,
                      "Playing reconciles cursor visibility and renders cursor");

                app.hud().update(app.sim().get_world_state(), 120);
                SDL_Event esc_down{};
                esc_down.type = SDL_KEYDOWN;
                esc_down.key.state = SDL_PRESSED;
                esc_down.key.keysym.sym = SDLK_ESCAPE;
                SDL_PushEvent(&esc_down);
                SDL_ShowCursor(SDL_ENABLE);
                const uint64_t draws_before_gm = app.renderer().software_cursor_draws();
                app.run_frame_with_delta(0.016f);
                check(app.game_menu_is_open(), "Esc opens desktop GameMenu panel during match");
                check(!sdl_cursor_is_visible() && app.renderer().software_cursor_draws() > draws_before_gm,
                      "GameMenu reconciles cursor visibility and renders cursor on top of settings panel");
                SDL_PushEvent(&esc_down);
                app.run_frame_with_delta(0.016f);
                check(!app.game_menu_is_open(), "Second Esc closes desktop GameMenu panel");

                // Explicit SDL_WINDOWEVENT_LEAVE -> restores visible OS cursor and suppresses game cursor
                SDL_WindowEvent leave_we{};
                leave_we.type = SDL_WINDOWEVENT;
                leave_we.event = SDL_WINDOWEVENT_LEAVE;
                app.handle_window_event(leave_we);
                check(app.pointer_outside() && app.pointer_left_explicitly(),
                      "SDL_WINDOWEVENT_LEAVE marks pointer_outside and pointer_left_explicitly");
                check(sdl_cursor_is_visible(), "SDL_WINDOWEVENT_LEAVE restores visible OS cursor");
                const uint64_t draws_outside = app.renderer().software_cursor_draws();
                app.run_frame_with_delta(0.016f);
                check(app.renderer().software_cursor_draws() == draws_outside && sdl_cursor_is_visible(),
                      "No game cursor drawn while pointer is outside window");

                // SDL_WINDOWEVENT_ENTER -> immediately hides OS arrow and resumes game cursor
                app.handle_window_event(enter_we);
                check(!app.pointer_outside() && !app.pointer_left_explicitly(),
                      "SDL_WINDOWEVENT_ENTER clears pointer_outside and pointer_left_explicitly");
                check(!sdl_cursor_is_visible(), "SDL_WINDOWEVENT_ENTER immediately hides OS arrow in software mode");
                app.run_frame_with_delta(0.016f);
                check(app.renderer().software_cursor_draws() > draws_outside,
                      "SDL_WINDOWEVENT_ENTER resumes game cursor rendering");

                // FOCUS_LOST -> restores OS cursor; FOCUS_GAINED clears explicit-leave latch
                SDL_WindowEvent blur_we{};
                blur_we.type = SDL_WINDOWEVENT;
                blur_we.event = SDL_WINDOWEVENT_FOCUS_LOST;
                app.handle_window_event(blur_we);
                check(!app.window_focused() && app.pointer_outside() && sdl_cursor_is_visible(),
                      "FOCUS_LOST restores visible OS cursor and marks pointer outside");

                SDL_WindowEvent gain_we{};
                gain_we.type = SDL_WINDOWEVENT;
                gain_we.event = SDL_WINDOWEVENT_FOCUS_GAINED;
                app.handle_window_event(gain_we);
                check(app.window_focused() && !app.pointer_left_explicitly(),
                      "FOCUS_GAINED restores focus and clears explicit-leave latch for immediate reconciliation");

                // Sequential Match 1 -> MapSelect -> Match 2 transition regression (#471 intermittent loss after game 1)
                app.handle_window_event(enter_we);
                app.return_to_map_select();
                check(app.state() == AppState::MapSelect && !app.pointer_left_explicitly(),
                      "Post-match return to MapSelect clears leave latch and refreshes cursor");
                const uint64_t draws_between_matches = app.renderer().software_cursor_draws();
                SDL_ShowCursor(SDL_ENABLE);
                app.run_frame_with_delta(0.016f);
                check(!sdl_cursor_is_visible() && app.renderer().software_cursor_draws() > draws_between_matches,
                      "Post-match MapSelect renders cursor cleanly after game 1");

                const bool started_second = app.start_game(small_map);
                check(started_second && app.state() == AppState::Playing,
                      "Starts second sequential match cleanly");
                if (started_second) {
                    const uint64_t draws_match2 = app.renderer().software_cursor_draws();
                    SDL_ShowCursor(SDL_ENABLE);
                    app.run_frame_with_delta(0.016f);
                    check(!sdl_cursor_is_visible() && app.renderer().software_cursor_draws() > draws_match2,
                          "Second sequential match keeps cursor visible with zero intermittent dropout");
                }
            }
            app.shutdown();
        }
        std::filesystem::remove(tmp_settings, ec);
        if (!env_is_dummy) {
            SDL_SetHint(SDL_HINT_VIDEODRIVER, nullptr);
            SDL_SetHint(SDL_HINT_AUDIODRIVER, nullptr);
        }
    }
}
