#include "ants_app/sdl_platform.hpp"

#include <cstddef>
#include <cstring>
#include <mutex>
#include <set>

namespace ants::app::sdl {

namespace {

struct DisplayList {
    SDL_DisplayID* ids{nullptr};
    int count{0};
    DisplayList() { ids = SDL_GetDisplays(&count); if (ids == nullptr) count = 0; }
    ~DisplayList() { SDL_free(ids); }
    DisplayList(const DisplayList&) = delete;
    DisplayList& operator=(const DisplayList&) = delete;
};

} // namespace

int display_count() {
    const DisplayList list;
    return list.count;
}

SDL_DisplayID display_id(int index) {
    const DisplayList list;
    if (index < 0 || index >= list.count) return 0;
    return list.ids[index];
}

int display_index(SDL_DisplayID id) {
    if (id == 0) return -1;
    const DisplayList list;
    for (int i = 0; i < list.count; ++i) {
        if (list.ids[i] == id) return i;
    }
    return -1;
}

int window_display_index(SDL_Window* window) {
    if (window == nullptr) return -1;
    return display_index(SDL_GetDisplayForWindow(window));
}

bool display_bounds(int index, SDL_Rect* out) {
    const SDL_DisplayID id = display_id(index);
    return id != 0 && SDL_GetDisplayBounds(id, out);
}

bool display_usable_bounds(int index, SDL_Rect* out) {
    const SDL_DisplayID id = display_id(index);
    return id != 0 && SDL_GetDisplayUsableBounds(id, out);
}

const char* display_name(int index) {
    const SDL_DisplayID id = display_id(index);
    return id != 0 ? SDL_GetDisplayName(id) : nullptr;
}

bool desktop_display_mode(int index, SDL_DisplayMode* out) {
    const SDL_DisplayID id = display_id(index);
    const SDL_DisplayMode* mode = id != 0 ? SDL_GetDesktopDisplayMode(id) : nullptr;
    if (mode == nullptr || out == nullptr) return false;
    *out = *mode;
    return true;
}

bool current_display_mode(int index, SDL_DisplayMode* out) {
    const SDL_DisplayID id = display_id(index);
    const SDL_DisplayMode* mode = id != 0 ? SDL_GetCurrentDisplayMode(id) : nullptr;
    if (mode == nullptr || out == nullptr) return false;
    *out = *mode;
    return true;
}

std::vector<SDL_DisplayMode> fullscreen_display_modes(int index) {
    std::vector<SDL_DisplayMode> modes;
    const SDL_DisplayID id = display_id(index);
    if (id == 0) return modes;
    int count = 0;
    SDL_DisplayMode** list = SDL_GetFullscreenDisplayModes(id, &count);
    if (list == nullptr) return modes;
    for (int i = 0; i < count; ++i) {
        if (list[i] != nullptr) modes.push_back(*list[i]);
    }
    SDL_free(list);
    return modes;
}

float display_content_scale(int index) {
    const SDL_DisplayID id = display_id(index);
    const float scale = id != 0 ? SDL_GetDisplayContentScale(id) : 0.0f;
    return scale > 0.0f ? scale : 1.0f;
}

SDL_Window* first_window() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    SDL_Window* first = (windows != nullptr && count > 0) ? windows[0] : nullptr;
    SDL_free(windows);
    return first;
}

bool is_fullscreen(SDL_Window* window) {
    return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

bool is_desktop_fullscreen(SDL_Window* window) {
    return is_fullscreen(window) && SDL_GetWindowFullscreenMode(window) == nullptr;
}

bool is_exclusive_fullscreen(SDL_Window* window) {
    return is_fullscreen(window) && SDL_GetWindowFullscreenMode(window) != nullptr;
}

bool set_desktop_fullscreen(SDL_Window* window) {
    if (window == nullptr) return false;
    if (!SDL_SetWindowFullscreenMode(window, nullptr)) return false;
    return SDL_SetWindowFullscreen(window, true);
}

bool set_exclusive_fullscreen(SDL_Window* window, const SDL_DisplayMode* mode) {
    if (window == nullptr) return false;
    if (mode == nullptr) {
        const SDL_DisplayMode* current = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
        if (current == nullptr) return false;
        if (!SDL_SetWindowFullscreenMode(window, current)) return false;
    } else if (!SDL_SetWindowFullscreenMode(window, mode)) {
        return false;
    }
    return SDL_SetWindowFullscreen(window, true);
}

bool set_windowed(SDL_Window* window) {
    return window != nullptr && SDL_SetWindowFullscreen(window, false);
}

bool render_output_size(SDL_Renderer* renderer, int* w, int* h) {
    if (w != nullptr) *w = 0;
    if (h != nullptr) *h = 0;
    if (renderer == nullptr) return false;
    if (SDL_Texture* target = SDL_GetRenderTarget(renderer)) {
        float tw = 0.0f;
        float th = 0.0f;
        if (!SDL_GetTextureSize(target, &tw, &th)) return false;
        if (w != nullptr) *w = static_cast<int>(tw);
        if (h != nullptr) *h = static_cast<int>(th);
        return true;
    }
    return SDL_GetRenderOutputSize(renderer, w, h);
}

const char* kept_text(const std::string& text) {
    static std::mutex lock;
    static std::set<std::string> kept;   // (a set's elements never move: the pointers stay good)
    const std::lock_guard<std::mutex> hold(lock);
    return kept.insert(text).first->c_str();
}

bool render_coordinates_to_window(SDL_Renderer* renderer, float x, float y, int* window_x, int* window_y) {
    float wx = 0.0f;
    float wy = 0.0f;
    const bool ok = renderer != nullptr && SDL_RenderCoordinatesToWindow(renderer, x, y, &wx, &wy);
    if (window_x != nullptr) *window_x = static_cast<int>(wx);
    if (window_y != nullptr) *window_y = static_cast<int>(wy);
    return ok;
}

bool read_pixels_rgba32(SDL_Renderer* renderer, const SDL_Rect* rect, void* pixels, int pitch) {
    if (renderer == nullptr || pixels == nullptr || pitch <= 0) return false;
    SDL_Surface* read = SDL_RenderReadPixels(renderer, rect);
    if (read == nullptr) return false;
    SDL_Surface* rgba = read->format == SDL_PIXELFORMAT_RGBA32 ? read : SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32);
    bool ok = rgba != nullptr && SDL_LockSurface(rgba);
    if (ok) {
        const size_t row_bytes = static_cast<size_t>(rgba->w) * 4u;
        const size_t copy = row_bytes < static_cast<size_t>(pitch) ? row_bytes : static_cast<size_t>(pitch);
        const auto* src = static_cast<const unsigned char*>(rgba->pixels);
        auto* dst = static_cast<unsigned char*>(pixels);
        for (int y = 0; y < rgba->h; ++y) {
            std::memcpy(dst + static_cast<size_t>(y) * static_cast<size_t>(pitch), src + static_cast<size_t>(y) * static_cast<size_t>(rgba->pitch), copy);
        }
        SDL_UnlockSurface(rgba);
    }
    if (rgba != nullptr && rgba != read) SDL_DestroySurface(rgba);
    SDL_DestroySurface(read);
    return ok;
}

} // namespace ants::app::sdl
