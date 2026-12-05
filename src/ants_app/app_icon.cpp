// The desktop game's window icon (app_icon.hpp).
#include "ants_app/app_icon.hpp"
#include "ants_app/png_decode.hpp"

#if defined(__has_include)
  #if __has_include(<SDL.h>)
    #include <SDL.h>
  #elif __has_include(<SDL2/SDL.h>)
    #include <SDL2/SDL.h>
  #endif
#else
  #include <SDL2/SDL.h>
#endif

#include <cstddef>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace ants::app::app_icon {

namespace {

constexpr const char* kAppIcon3dRelPath = "assets/ui_3d/app_icon_3d.png";
constexpr std::streamsize kMaxIconPngBytes = 16 * 1024 * 1024;

struct IconColor {
    char key;
    uint8_t r, g, b;
};
#include "app_icon_data.inc"

const IconColor* color_of(char key) {
    for (const IconColor& c : kIconColors) {
        if (c.key == key) return &c;
    }
    return nullptr;
}

SDL_Surface* surface_from_rgba(int32_t width, int32_t height, const std::vector<uint8_t>& pixels) {
    if (width <= 0 || height <= 0) return nullptr;
    const size_t w = static_cast<size_t>(width);
    const size_t h = static_cast<size_t>(height);
    if (pixels.size() != w * h * 4u) return nullptr;
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_RGBA32);
    if (surface == nullptr) return nullptr;
    const size_t row = w * 4u;
    for (size_t y = 0; y < h; ++y) {         // (row by row: the surface's rows may be longer than the picture's)
        std::memcpy(static_cast<uint8_t*>(surface->pixels) + y * static_cast<size_t>(surface->pitch), &pixels[y * row], row);
    }
    return surface;
}

bool read_and_decode_png(const std::string& path, DecodedImage& out) {
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamsize size = in.tellg();
    if (size <= 0 || size > kMaxIconPngBytes) return false;
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) return false;
    return decode_png_rgba(bytes.data(), bytes.size(), out) && out.width > 0 && out.height > 0;
}

std::string join_data_root(const std::string& data_root, const char* rel_path) {
    if (data_root.empty()) return std::string(rel_path);
    const char last = data_root.back();
    if (last == '/' || last == '\\') return data_root + rel_path;
    return data_root + "/" + rel_path;
}

}  // namespace

std::vector<uint8_t> rgba(int32_t zoom) {
    if (zoom < 1 || zoom > kMaxZoom) return {};
    const size_t side = static_cast<size_t>(kCells) * static_cast<size_t>(zoom);
    std::vector<uint8_t> out(side * side * 4, 0);
    for (size_t cy = 0; cy < static_cast<size_t>(kCells); ++cy) {
        for (size_t cx = 0; cx < static_cast<size_t>(kCells); ++cx) {
            const IconColor* color = color_of(kIconRows[cy][cx]);
            if (color == nullptr) continue;                          // '.': transparent
            const uint8_t cell[4] = {color->r, color->g, color->b, 255};
            for (size_t y = cy * static_cast<size_t>(zoom); y < (cy + 1) * static_cast<size_t>(zoom); ++y) {
                for (size_t x = cx * static_cast<size_t>(zoom); x < (cx + 1) * static_cast<size_t>(zoom); ++x) {
                    std::memcpy(&out[(y * side + x) * 4], cell, 4);
                }
            }
        }
    }
    return out;
}

int32_t window_zoom() {
#if defined(__APPLE__)
    return 16;
#else
    return 2;
#endif
}

SDL_Surface* make_surface(int32_t zoom) {
    const std::vector<uint8_t> pixels = rgba(zoom);
    if (pixels.empty()) return nullptr;
    const int32_t side = kCells * zoom;
    return surface_from_rgba(side, side, pixels);
}

bool set_window_icon(SDL_Window* window) {
    if (window == nullptr) return false;
    SDL_Surface* surface = make_surface(window_zoom());
    if (surface == nullptr) return false;
    SDL_SetWindowIcon(window, surface);                              // (SDL keeps its own copy: the surface is ours to free)
    SDL_FreeSurface(surface);
    return true;
}

SDL_Surface* make_surface_3d(const std::string& data_root) {
    DecodedImage img;
    bool loaded = false;
    if (!data_root.empty()) {
        loaded = read_and_decode_png(join_data_root(data_root, kAppIcon3dRelPath), img);
    }
    if (!loaded) {
        loaded = read_and_decode_png(kAppIcon3dRelPath, img);
    }
    if (loaded) {
        SDL_Surface* surface = surface_from_rgba(img.width, img.height, img.rgba);
        if (surface != nullptr) return surface;
    }
    return make_surface(window_zoom());
}

bool set_window_icon_3d(SDL_Window* window, const std::string& data_root) {
    if (window == nullptr) return false;
    SDL_Surface* surface = make_surface_3d(data_root);
    if (surface == nullptr) return false;
    SDL_SetWindowIcon(window, surface);
    SDL_FreeSurface(surface);
    return true;
}

}  // namespace ants::app::app_icon
