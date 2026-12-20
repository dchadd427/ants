#pragma once

// Authoritative desktop/3D cursor visibility and pointer-presence reconciliation policy (#471).
// Keeps OS hardware cursor visibility (`SDL_ShowCursor`), 3D hardware cursor binding
// (`apply_hardware_cursor_3d` / `restore_default_cursor`), software cursor fallback
// (`render_software_cursor`), and stale `pointer_outside_` startup/transition recovery in one
// pure, unit-testable truth table shared across startup, window/menu/match transitions, and render_frame().

#include <cstdint>

#include "ants_app/renderer.hpp"

namespace ants::app {

struct CursorVisibilityInputs {
    bool headless{false};
    bool window_focused{true};
    bool pointer_outside{false};
    bool pointer_left_explicitly{false};
    bool touch_pointer_lifted{false};
    bool has_sdl_mouse_focus{false};
    bool global_mouse_inside_window{false};
    bool uses_hardware_cursor_3d{false};
    bool sdl_cursor_visible{true};
    bool bake_software_cursor{false};
    CursorType desired_cursor{CursorType::Normal};
};

struct CursorVisibilityPlan {
    bool reconcile_pointer_inside{false};
    bool pointer_outside_after{false};
    bool want_sdl_cursor_visible{true};
    bool call_sdl_show_cursor{false};
    bool call_sdl_hide_cursor{false};
    bool apply_hardware_cursor_3d{false};
    bool restore_default_os_cursor{false};
    bool draw_software_cursor{false};
    CursorType cursor_type{CursorType::Normal};
};

constexpr bool point_inside_window_rect(int32_t gx, int32_t gy,
                                        int32_t win_x, int32_t win_y,
                                        int32_t win_w, int32_t win_h) noexcept {
    return win_w > 0 && win_h > 0 &&
           gx >= win_x && gy >= win_y &&
           gx < win_x + win_w && gy < win_y + win_h;
}

constexpr CursorVisibilityPlan compute_cursor_visibility_plan(const CursorVisibilityInputs& in) noexcept {
    CursorVisibilityPlan plan{};
    plan.cursor_type = in.desired_cursor;
    plan.pointer_outside_after = in.pointer_outside;

    if (in.headless) {
        plan.want_sdl_cursor_visible = in.sdl_cursor_visible;
        plan.draw_software_cursor = !in.pointer_outside &&
                                    (!in.uses_hardware_cursor_3d || in.bake_software_cursor);
        return plan;
    }

    if (in.window_focused && in.pointer_outside && !in.touch_pointer_lifted &&
        (in.has_sdl_mouse_focus || (!in.pointer_left_explicitly && in.global_mouse_inside_window))) {
        plan.reconcile_pointer_inside = true;
        plan.pointer_outside_after = false;
    }

    const bool outside = plan.pointer_outside_after;
    if (in.uses_hardware_cursor_3d) {
        plan.want_sdl_cursor_visible = true;
        plan.call_sdl_show_cursor = !in.sdl_cursor_visible;
        plan.call_sdl_hide_cursor = false;
        if (!outside) {
            plan.apply_hardware_cursor_3d = true;
            plan.restore_default_os_cursor = false;
            plan.draw_software_cursor = in.bake_software_cursor;
        } else {
            plan.apply_hardware_cursor_3d = false;
            plan.restore_default_os_cursor = true;
            plan.draw_software_cursor = false;
        }
    } else if (outside) {
        plan.want_sdl_cursor_visible = true;
        plan.call_sdl_show_cursor = !in.sdl_cursor_visible;
        plan.call_sdl_hide_cursor = false;
        plan.apply_hardware_cursor_3d = false;
        plan.restore_default_os_cursor = true;
        plan.draw_software_cursor = false;
    } else {
        plan.want_sdl_cursor_visible = false;
        plan.call_sdl_show_cursor = false;
        plan.call_sdl_hide_cursor = in.sdl_cursor_visible;
        plan.apply_hardware_cursor_3d = false;
        plan.restore_default_os_cursor = true;
        plan.draw_software_cursor = true;
    }
    return plan;
}

}  // namespace ants::app
