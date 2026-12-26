#pragma once

// The few places where SDL3 changed a model, not just a name (docs/NEXTGEN_ENGINE_UPGRADE.md, Stage 1), in one header:
//
//   Displays     SDL2 numbered the displays 0 .. n-1; SDL3 gives each a non-zero SDL_DisplayID. The game (its settings, its Display menu, the
//                --display option, the tests' display probe) keeps the 0-based index; these helpers turn it into the ID at the SDL call.
//   Fullscreen   SDL2 had two flags (SDL_WINDOW_FULLSCREEN: exclusive, SDL_WINDOW_FULLSCREEN_DESKTOP: borderless at the desktop's mode); SDL3 has
//                one flag, and a window is exclusive when a fullscreen display mode is set on it (SDL_SetWindowFullscreenMode), borderless when not.
//   Time         an SDL3 event's timestamp is in nanoseconds; the game's clocks (double clicks, touch holds) count milliseconds.

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ants::app::sdl {

// Displays (index: 0 .. display_count() - 1, the order of SDL_GetDisplays)
int display_count();
SDL_DisplayID display_id(int index);                    // 0 (no display) for an index out of range
int display_index(SDL_DisplayID id);                    // -1 for an unknown ID
int window_display_index(SDL_Window* window);           // -1 when SDL cannot tell
bool display_bounds(int index, SDL_Rect* out);
bool display_usable_bounds(int index, SDL_Rect* out);
const char* display_name(int index);                    // nullptr when there is none
bool desktop_display_mode(int index, SDL_DisplayMode* out);
bool current_display_mode(int index, SDL_DisplayMode* out);
std::vector<SDL_DisplayMode> fullscreen_display_modes(int index);   // largest first, as SDL lists them
float display_content_scale(int index);                 // 1.0 when SDL cannot tell (SDL3's replacement for the DPI query)

// Windows
// The first open window (the game's: it opens one): SDL2's window IDs started at 1, SDL3's come from a counter it shares with displays and other objects
SDL_Window* first_window();

// Fullscreen
bool is_fullscreen(SDL_Window* window);                 // either kind
bool is_desktop_fullscreen(SDL_Window* window);         // fullscreen without a display mode of its own (SDL2's SDL_WINDOW_FULLSCREEN_DESKTOP)
bool is_exclusive_fullscreen(SDL_Window* window);       // fullscreen with a display mode set (SDL2's SDL_WINDOW_FULLSCREEN alone)
bool set_desktop_fullscreen(SDL_Window* window);
bool set_exclusive_fullscreen(SDL_Window* window, const SDL_DisplayMode* mode);   // mode nullptr: the display's current mode
bool set_windowed(SDL_Window* window);

// Rendering
// SDL2's SDL_RenderReadPixels(renderer, rect, format, pixels, pitch): SDL3 returns a new surface instead; this copies it, as RGBA32, into the caller's
// buffer (rows of `pitch` bytes). rect nullptr: the whole render target. False when SDL cannot read it.
bool read_pixels_rgba32(SDL_Renderer* renderer, const SDL_Rect* rect, void* pixels, int pitch);
// SDL2's SDL_GetRendererOutputSize: the bound render target's size, else the window's whole output in pixels. (SDL3's SDL_GetCurrentRenderOutputSize gives
// the logical presentation's area instead when one is set: a 16:9 canvas in a 4:3 window is 1280 x 720 of the 1280 x 960.)
bool render_output_size(SDL_Renderer* renderer, int* w, int* h);
// SDL2's SDL_RenderLogicalToWindow (whole window pixels, truncated as SDL2 did): SDL3's SDL_RenderCoordinatesToWindow gives floats
bool render_coordinates_to_window(SDL_Renderer* renderer, float x, float y, int* window_x, int* window_y);

// Events
// SDL3's text events point at their text (SDL2's held a char[32]): a text event that the program makes itself points at this, the same text kept for the
// rest of the run (one copy of each different text: the strings a program types are few)
const char* kept_text(const std::string& text);

// Time
constexpr uint32_t event_ms(Uint64 timestamp_ns) noexcept { return static_cast<uint32_t>(timestamp_ns / 1000000u); }
constexpr Uint64 ms_to_event_ns(uint32_t ms) noexcept { return static_cast<Uint64>(ms) * 1000000u; }
inline uint32_t ticks_ms() noexcept { return static_cast<uint32_t>(SDL_GetTicks()); }   // SDL2's 32-bit SDL_GetTicks (wraps after 49.7 days, as before)

} // namespace ants::app::sdl
