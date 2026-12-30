# Steam v1 Menu & Gameplay Cursor Visibility Synchronization (Issue #443)

## Overview

On Windows SDL3 desktop launches (both OpenGL 3.3 Core and native `SDL_GPU` Direct3D 12 / Vulkan), the mouse cursor could become invisible across the Steam v1 menus (`StartMenu`, `MapSelect`, `OnlineLobbies`, `GameMenu`, and `Scorecard`).

## Root Causes

1. **Premature Startup `SDL_HideCursor()` Race:** `Application::init()` previously called `SDL_HideCursor()` right after `SDL_CreateWindowWithProperties()` before `Renderer::init()` and `Renderer::enable_view_3d()` finished loading the 15 custom 3D hardware cursors (`assets/ui_3d/cursors/*.png`).
2. **Unreconciled `SDL_CursorVisible()` in `apply_hardware_cursor_3d()` and `render_frame()`:** `Renderer::apply_hardware_cursor_3d()` called `SDL_SetCursor(cur)` without ensuring `SDL_CursorVisible()` was `true` (which on Windows SDL3 leaves the Win32 `HCURSOR` hidden at `NULL`), and returned early whenever `idx == hw_cursor_applied_` (`0 == Normal` across every menu screen) without checking `SDL_CursorVisible()` or `SDL_GetCursor() == cur`. Meanwhile `Application::render_frame()` never reconciled `SDL_ShowCursor()` vs `SDL_HideCursor()`.
3. **Stale `pointer_outside_` Across Startup, Focus Return, and Menu Transitions:** When a window opened under a stationary desktop cursor (or regained focus after `SDL_EVENT_WINDOW_FOCUS_LOST` / borderless-fullscreen transition) before the first `WM_MOUSEMOVE`, `pointer_outside_` could remain `true`, skipping both 3D hardware cursor binding and software 3D cursor rendering.
4. **Non-Owning `SDL_CreateSurfaceFrom` Buffer & Runtime Fallback Sync:** `Renderer::ensure_cursors_3d_loaded()` wrapped a temporary stack `std::vector<uint8_t>` via `SDL_CreateSurfaceFrom()`, and `Renderer::set_hardware_cursor_enabled(false)` did not clear `hw_cursors_ready_` or `uses_hardware_cursor_3d()` after initial load.

## Architecture & Fix

- **Pure Policy Helper (`include/ants_app/cursor_visibility.hpp`):** `compute_cursor_visibility_plan()` and `point_inside_window_rect()` compute a deterministic per-frame and per-transition `CursorVisibilityPlan`:
  - Reconciles stale `pointer_outside_ == true` (when `window_focused_` and `!pointer_left_explicitly_`) as soon as `SDL_GetMouseFocus() == window_` or global desktop mouse coordinates fall within the window bounds, seeding logical `(mouse_screen_x_, mouse_screen_y_)` via `window_to_logical()` and forwarding initial hover to active 3D menus.
  - Preserves explicit leave states (`pointer_left_explicitly_ == true` from `SDL_EVENT_WINDOW_MOUSE_LEAVE`, outside mouse button release, or lifted touchscreen fingers) so edge scrolling never triggers when the pointer has left.
  - Guarantees `SDL_CursorVisible() == true` (`SDL_ShowCursor()`) whenever 3D hardware cursors are active (`uses_hardware_cursor_3d()`) or the pointer is outside the window, binding the active 3D hardware cursor inside and restoring the default OS cursor outside.
  - Guarantees `SDL_CursorVisible() == false` (`SDL_HideCursor()`) when software 3D cursor fallback is active inside the window, rendering the crisp software 3D cursor on top of every menu and gameplay frame with zero double-cursor artifact.
- **Owned SDL3 Cursor Surface & Guarded Hardware Re-bind (`src/ants_app/renderer_units.cpp`):** Allocates SDL-owned surfaces via `SDL_CreateSurface()` before `SDL_CreateColorCursor()`, re-shows and re-binds `SDL_SetCursor(cur)` whenever `!SDL_CursorVisible()` or `SDL_GetCursor() != cur`, and synchronizes `set_hardware_cursor_enabled()` across live hardware/software fallback transitions.
- **Authoritative Enforcement Across All Transitions:** `Application::sync_cursor_visibility()` runs at startup, on every `render_frame()`, on focus/enter/leave/restore/resize window events, on display-mode / fullscreen switches, on cursor-size changes, and upon entering `StartMenu`, `OnlineLobbies`, `MapSelect`, and `GameMenu`.
