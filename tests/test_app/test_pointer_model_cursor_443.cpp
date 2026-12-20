// Regression tests for GitHub Issue #443 (`fix(input,ui): mouse cursor invisible on Steam v1 menus`):
// authoritative cursor visibility synchronization (`cursor_visibility.hpp`), startup hidden-cursor race recovery,
// stale `pointer_outside_` reconciliation, menu screen transitions (`StartMenu`, `OnlineLobbies`, `MapSelect`, `GameMenu`),
// hardware vs software 3D cursor fallback, and focus/enter/leave window event sequences.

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

void test_cursor_visibility_443() {
    g_group = "cursor visibility #443";
    std::printf("[pointer] Issue #443: authoritative cursor visibility sync across startup, menus, hardware/software fallback, and focus/enter/leave\n");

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
        // Explicit MOUSE_LEAVE / lifted touch finger / unfocused window must NOT be overridden
        CursorVisibilityInputs left{};
        left.window_focused = true;
        left.pointer_outside = true;
        left.pointer_left_explicitly = true;
        left.has_sdl_mouse_focus = true;
        left.global_mouse_inside_window = true;
        left.uses_hardware_cursor_3d = false;
        left.sdl_cursor_visible = false;
        const CursorVisibilityPlan pl = compute_cursor_visibility_plan(left);
        check(!pl.reconcile_pointer_inside && pl.pointer_outside_after,
              "explicit MOUSE_LEAVE / touch lift keeps pointer_outside true until next motion/enter");
        check(pl.want_sdl_cursor_visible && pl.call_sdl_show_cursor && pl.restore_default_os_cursor && !pl.draw_software_cursor,
              "outside window restores visible default OS cursor and suppresses software cursor");

        CursorVisibilityInputs blurred = left;
        blurred.window_focused = false;
        blurred.has_sdl_mouse_focus = true;
        blurred.pointer_left_explicitly = false;
        const CursorVisibilityPlan pb = compute_cursor_visibility_plan(blurred);
        check(!pb.reconcile_pointer_inside && pb.pointer_outside_after && pb.want_sdl_cursor_visible && pb.call_sdl_show_cursor,
              "unfocused window never hides OS cursor or claims pointer inside even if SDL mouse focus lingers");
    }
    {
        // Software 3D cursor fallback + F12 clipboard screenshot bake + headless parity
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

        CursorVisibilityInputs bake{};
        bake.uses_hardware_cursor_3d = true;
        bake.sdl_cursor_visible = true;
        bake.bake_software_cursor = true;
        const CursorVisibilityPlan pk = compute_cursor_visibility_plan(bake);
        check(pk.apply_hardware_cursor_3d && pk.draw_software_cursor,
              "clipboard screenshot bake composites software cursor alongside active hardware cursor");

        CursorVisibilityInputs hl{};
        hl.headless = true;
        hl.pointer_outside = false;
        hl.sdl_cursor_visible = false;
        const CursorVisibilityPlan ph = compute_cursor_visibility_plan(hl);
        check(!ph.call_sdl_show_cursor && !ph.call_sdl_hide_cursor && !ph.apply_hardware_cursor_3d && ph.draw_software_cursor,
              "headless run performs zero SDL OS cursor mutations while drawing software cursor");
    }

    // 2. Live hidden-window 3D hardware & software cursor verification on OpenGL 3.3 Core AND SDL_GPU (Direct3D 12 / Vulkan)
    const char* env_drv = std::getenv("SDL_VIDEO_DRIVER");
    const bool env_is_dummy = (env_drv != nullptr && std::strcmp(env_drv, "dummy") == 0);
    if (!env_is_dummy) {
        const char* env_models = std::getenv("ANTS_MODELS_DIR");
        const std::string models_dir =
            ants::app::render3d::discover_models_3d_dir({}, env_models != nullptr ? std::string(env_models) : std::string());
        ants::assets::AssetArchive archive;
        if (archive.load_metadata_file("assets/metadata/anim_meta.bin") && SDL_Init(SDL_INIT_VIDEO)) {
            const BackendKind backends[2] = {BackendKind::Gl2d, BackendKind::Gpu2d};
            for (BackendKind kind : backends) {
                const char* bname = (kind == BackendKind::Gl2d) ? "OpenGL 3D" : "SDL_GPU 3D";
                SDL_WindowFlags wflags = SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
                if (kind == BackendKind::Gl2d) {
                    Gl2dBackend::configure_gl_attributes();
                    wflags |= SDL_WINDOW_OPENGL;
                }
                SDL_Window* win = SDL_CreateWindow("ants_cursor_443_hidden", 960, 540, wflags);
                if (win != nullptr) {
                    Renderer renderer;
                    renderer.set_hardware_cursor_enabled(true);
                    if (renderer.init(win, archive, kind)) {
                        renderer.set_canvas_size(960, 540);
                        std::string err3d;
                        if (renderer.enable_view_3d(models_dir, &err3d)) {
                            check(renderer.uses_hardware_cursor_3d(),
                                  std::string(bname) + ": 3D hardware cursors load from assets/ui_3d/cursors/");
                            // Simulate startup SDL_HideCursor() race and verify authoritative recovery across menu/gameplay cursor types
                            SDL_HideCursor();
                            check(!SDL_CursorVisible(), std::string(bname) + ": simulated startup hidden cursor");
                            const CursorType types[4] = {
                                CursorType::Normal, CursorType::Select, CursorType::Move, CursorType::Attack
                            };
                            for (CursorType ct : types) {
                                SDL_HideCursor();
                                renderer.apply_hardware_cursor_3d(ct);
                                check(SDL_CursorVisible(),
                                      std::string(bname) + ": apply_hardware_cursor_3d restores SDL_CursorVisible()");
                                check(renderer.applied_hardware_cursor_3d() == static_cast<int32_t>(ct),
                                      std::string(bname) + ": active 3D hardware cursor index bound");
                            }
                            // Verify cursor-size reload while hidden recovers cleanly
                            SDL_HideCursor();
                            renderer.set_cursor_size_3d(65);
                            renderer.apply_hardware_cursor_3d(CursorType::Normal);
                            check(SDL_CursorVisible() && renderer.applied_hardware_cursor_3d() == 0,
                                  std::string(bname) + ": resized 3D hardware cursor stays visible");

                            // Verify live fallback to software 3D cursor and back to hardware 3D cursor
                            renderer.set_hardware_cursor_enabled(false);
                            check(!renderer.uses_hardware_cursor_3d() && renderer.applied_hardware_cursor_3d() == -1,
                                  std::string(bname) + ": disabling hardware cursor switches cleanly to software fallback");
                            const uint64_t sw0 = renderer.software_cursor_draws();
                            renderer.begin_frame();
                            renderer.render_software_cursor(CursorType::Normal, 480, 270, 0u);
                            renderer.end_frame();
                            check(renderer.software_cursor_draws() == sw0 + 1u,
                                  std::string(bname) + ": software 3D cursor renders cleanly");

                            renderer.set_hardware_cursor_enabled(true);
                            check(renderer.uses_hardware_cursor_3d(),
                                  std::string(bname) + ": re-enabling hardware cursor reloads 3D hardware cursors");
                            renderer.restore_default_cursor();
                            SDL_ShowCursor();
                        }
                        renderer.shutdown();
                    }
                    SDL_DestroyWindow(win);
                }
            }
            SDL_Quit();
        }
    }

    // 3. End-to-end Application lifecycle across StartMenu, Options (GameMenu), MapSelect, Playing, and focus/enter/leave
    {
        std::error_code ec;
        const std::filesystem::path tmp_settings =
            std::filesystem::temp_directory_path(ec) / "ants_cursor_443_test_settings.ini";
        std::filesystem::remove(tmp_settings, ec);

        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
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
            SDL_Event enter_ev{};
            enter_ev.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
            app.handle_window_event(enter_ev.window);

            SDL_Event motion_ev{};
            motion_ev.type = SDL_EVENT_MOUSE_MOTION;
            motion_ev.motion.x = 420.0f;
            motion_ev.motion.y = 260.0f;
            SDL_PushEvent(&motion_ev);

            // Simulate startup race where OS cursor was left visible while software cursor is active on StartMenu
            SDL_ShowCursor();
            const uint64_t draws_before_start = app.renderer().software_cursor_draws();
            app.run_frame_with_delta(0.016f);
            check(!app.pointer_outside(), "StartMenu keeps pointer active inside window");
            check(!SDL_CursorVisible(), "StartMenu hides OS cursor when software cursor fallback is active");
            check(app.renderer().software_cursor_draws() > draws_before_start,
                  "StartMenu renders software cursor on frame 1");

            // Transition to MapSelect and verify cursor reconciliation
            const uint64_t draws_before_map_select = app.renderer().software_cursor_draws();
            app.return_to_map_select();
            check(app.state() == AppState::MapSelect, "Transitions cleanly to MapSelect");
            SDL_ShowCursor();
            app.run_frame_with_delta(0.016f);
            check(!SDL_CursorVisible() && app.renderer().software_cursor_draws() > draws_before_map_select,
                  "MapSelect reconciles cursor visibility and renders cursor cleanly");

            // Start match -> Playing + in-game Options menu + Leave/Enter + Focus Lost/Gained
            const bool started = app.start_game("assets/maps/SMALL.LVL");
            check(started && app.state() == AppState::Playing, "Starts Playing match from MapSelect");
            if (started) {
                const uint64_t draws_before_play = app.renderer().software_cursor_draws();
                SDL_ShowCursor();
                app.run_frame_with_delta(0.016f);
                check(!SDL_CursorVisible() && app.renderer().software_cursor_draws() > draws_before_play,
                      "Playing reconciles cursor visibility and renders cursor");

                // Dismiss initial match-start dialog if open, then open & close in-game Options (GameMenu) via Esc
                app.hud().update(app.sim().get_world_state(), 120);
                SDL_Event esc_down{};
                esc_down.type = SDL_EVENT_KEY_DOWN;
                esc_down.key.key = SDLK_ESCAPE;
                esc_down.key.down = true;
                SDL_PushEvent(&esc_down);
                SDL_ShowCursor();
                const uint64_t draws_before_gm = app.renderer().software_cursor_draws();
                app.run_frame_with_delta(0.016f);
                check(app.game_menu_is_open(), "Esc opens desktop GameMenu panel during match");
                check(!SDL_CursorVisible() && app.renderer().software_cursor_draws() > draws_before_gm,
                      "GameMenu reconciles cursor visibility and renders cursor on top of settings panel");
                SDL_PushEvent(&esc_down);
                app.run_frame_with_delta(0.016f);
                check(!app.game_menu_is_open(), "Second Esc closes desktop GameMenu panel");

                // Explicit MOUSE_LEAVE -> restores visible OS cursor and suppresses game cursor
                SDL_WindowEvent leave_we{};
                leave_we.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
                app.handle_window_event(leave_we);
                check(app.pointer_outside() && app.pointer_left_explicitly(),
                      "MOUSE_LEAVE marks pointer_outside and pointer_left_explicitly");
                check(SDL_CursorVisible(), "MOUSE_LEAVE restores visible OS cursor");
                const uint64_t draws_outside = app.renderer().software_cursor_draws();
                app.run_frame_with_delta(0.016f);
                check(app.renderer().software_cursor_draws() == draws_outside && SDL_CursorVisible(),
                      "No game cursor drawn while pointer is outside window");

                // MOUSE_ENTER -> immediately hides OS arrow and resumes game cursor
                SDL_WindowEvent enter_we{};
                enter_we.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
                app.handle_window_event(enter_we);
                check(!app.pointer_outside() && !app.pointer_left_explicitly(),
                      "MOUSE_ENTER clears pointer_outside and pointer_left_explicitly");
                check(!SDL_CursorVisible(), "MOUSE_ENTER immediately hides OS arrow in software mode");
                app.run_frame_with_delta(0.016f);
                check(app.renderer().software_cursor_draws() > draws_outside,
                      "MOUSE_ENTER resumes game cursor rendering");

                // FOCUS_LOST -> restores OS cursor; FOCUS_GAINED clears explicit-leave latch
                SDL_WindowEvent blur_we{};
                blur_we.type = SDL_EVENT_WINDOW_FOCUS_LOST;
                app.handle_window_event(blur_we);
                check(!app.window_focused() && app.pointer_outside() && SDL_CursorVisible(),
                      "FOCUS_LOST restores visible OS cursor and marks pointer outside");

                SDL_WindowEvent gain_we{};
                gain_we.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
                app.handle_window_event(gain_we);
                check(app.window_focused() && !app.pointer_left_explicitly(),
                      "FOCUS_GAINED restores focus and clears explicit-leave latch for immediate reconciliation");
            }
            app.shutdown();
        }
        std::filesystem::remove(tmp_settings, ec);
        if (!env_is_dummy) {
            SDL_SetHint(SDL_HINT_VIDEO_DRIVER, nullptr);
            SDL_SetHint(SDL_HINT_AUDIO_DRIVER, nullptr);
        }
    }
}
