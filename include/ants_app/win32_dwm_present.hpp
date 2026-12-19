#pragma once

#include <cstdint>
#if defined(__has_include) && __has_include(<SDL.h>)
#include <SDL.h>
#else
#include <SDL2/SDL.h>
#endif

namespace ants::app {

struct Win32DwmCompositionPlan {
    bool extend_frame{false};
    int32_t frame_margin{0};
    bool disable_rounded_corners{false};
    bool hide_window_border{false};
    bool enforce_opaque_backbuffer_alpha{false};

    constexpr bool operator==(const Win32DwmCompositionPlan& other) const noexcept {
        return extend_frame == other.extend_frame && frame_margin == other.frame_margin &&
               disable_rounded_corners == other.disable_rounded_corners && hide_window_border == other.hide_window_border &&
               enforce_opaque_backbuffer_alpha == other.enforce_opaque_backbuffer_alpha;
    }
    constexpr bool operator!=(const Win32DwmCompositionPlan& other) const noexcept { return !(*this == other); }
};

constexpr Win32DwmCompositionPlan compute_win32_dwm_composition_plan(
    bool is_windows, bool headless, bool is_opengl, uint32_t sdl_window_flags) noexcept {
    if (is_windows && !headless && is_opengl &&
        (sdl_window_flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN_DESKTOP) {
        // Extend across the whole client area without resizing the window or exposing a one-pixel edge.
        return {true, -1, true, true, true};
    }
    return {};
}

/// Applies or resets Windows DWM frame composition attributes for the given SDL window.
/// Returns true if DwmExtendFrameIntoClientArea succeeded on Windows, false otherwise.
bool apply_win32_dwm_composition(SDL_Window* window, const Win32DwmCompositionPlan& plan) noexcept;

/// Waits for the Windows DWM compositor to finish latching the last swap (no-op on non-Windows).
void flush_win32_dwm_composition() noexcept;

} // namespace ants::app
