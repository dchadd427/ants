// Sdl2dBackend: thin IRenderBackend2D implementation delegating directly to SDL_Renderer.
// Preserves exact existing SDL2 behavior for --headless, SDL_VIDEO_DRIVER=dummy, pixel-parity tests, and fallback.

#include "ants_app/render_backend.hpp"
#include "ants_app/sdl_platform.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace ants::app {

namespace {

SDL_BlendMode to_sdl_blend(BlendMode mode) noexcept {
    switch (mode) {
        case BlendMode::Blend: return SDL_BLENDMODE_BLEND;
        case BlendMode::Add:   return SDL_BLENDMODE_ADD;
        case BlendMode::None:
        default:               return SDL_BLENDMODE_NONE;
    }
}

SDL_ScaleMode to_sdl_scale(ScaleMode mode) noexcept {
    return mode == ScaleMode::Linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
}

SDL_TextureAccess to_sdl_access(TextureAccess access) noexcept {
    switch (access) {
        case TextureAccess::Streaming: return SDL_TEXTUREACCESS_STREAMING;
        case TextureAccess::Target:    return SDL_TEXTUREACCESS_TARGET;
        case TextureAccess::Static:
        default:                       return SDL_TEXTUREACCESS_STATIC;
    }
}

// SDL2's renderer turned the mouse's and the fingers' window coordinates into the canvas's with an event watch, as the events were queued (SDL_PushEvent and
// the window system's own; not SDL_PeepEvents). SDL3's renderer does not: this watch does what SDL2's did, so that the game and its tests see the same events.
//   mouse motion and buttons of the renderer's window: canvas pixels (SDL_ConvertEventToRenderCoordinates); an event of no window (ID 0) is left as it is
//   fingers: a fraction of the canvas (SDL2's), from SDL3's fraction of the window (SDL_ConvertEventToRenderCoordinates gives canvas pixels: divided here)
//   the wheel: not converted (SDL2 left its position alone: the application reads it as window coordinates)
bool SDLCALL convert_pointer_event(void* userdata, SDL_Event* event) {
    SDL_Renderer* renderer = static_cast<SDL_Renderer*>(userdata);
    if (renderer == nullptr || event == nullptr) return true;
    switch (event->type) {
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            SDL_ConvertEventToRenderCoordinates(renderer, event);   // (it converts an event of the renderer's window only)
            break;
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_CANCELED: {
            SDL_Window* window = SDL_GetRenderWindow(renderer);
            if (window == nullptr) break;
            int lw = 0;
            int lh = 0;
            SDL_GetRenderLogicalPresentation(renderer, &lw, &lh, nullptr);
            if (lw <= 0 || lh <= 0) ants::app::sdl::render_output_size(renderer, &lw, &lh);
            if (lw <= 0 || lh <= 0) break;
            const SDL_WindowID own = event->tfinger.windowID;
            event->tfinger.windowID = SDL_GetWindowID(window);    // (SDL2 converted every finger: SDL3 converts the window's)
            SDL_ConvertEventToRenderCoordinates(renderer, event);
            event->tfinger.windowID = own;
            event->tfinger.x /= static_cast<float>(lw);
            event->tfinger.y /= static_cast<float>(lh);
            event->tfinger.dx /= static_cast<float>(lw);
            event->tfinger.dy /= static_cast<float>(lh);
            break;
        }
        default:
            break;
    }
    return true;
}

SDL_FRect to_frect(const SDL_Rect& r) noexcept {
    return SDL_FRect{static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h)};
}

}  // namespace

Sdl2dBackend::~Sdl2dBackend() {
    shutdown();
}

SDL_Texture* Sdl2dBackend::unpack(TextureHandle h) noexcept {
    return reinterpret_cast<SDL_Texture*>(static_cast<uintptr_t>(h.id));
}

TextureHandle Sdl2dBackend::pack(SDL_Texture* t) noexcept {
    return TextureHandle{static_cast<uint64_t>(reinterpret_cast<uintptr_t>(t))};
}

bool Sdl2dBackend::init(SDL_Window* window) {
    shutdown();
    window_ = window;
    last_error_.clear();
    if (window_ == nullptr) {
        last_error_ = "window is null";
        return false;
    }

    // SDL picks the best accelerated driver; SDL3 has no flags at creation (vsync is a property, set after)
    renderer_ = SDL_CreateRenderer(window_, nullptr);
    if (renderer_ == nullptr) {
        renderer_ = SDL_CreateRenderer(window_, SDL_SOFTWARE_RENDERER);
        if (renderer_ == nullptr) {
            last_error_ = SDL_GetError();
            return false;
        }
    }
    SDL_SetRenderVSync(renderer_, 1);

    const SDL_PropertiesID props = SDL_GetRendererProperties(renderer_);
    const char* name = SDL_GetRendererName(renderer_);
    software_ = name != nullptr && SDL_strcmp(name, SDL_SOFTWARE_RENDERER) == 0;
    vsync_active_ = SDL_GetNumberProperty(props, SDL_PROP_RENDERER_VSYNC_NUMBER, 0) != 0;
    const Sint64 max_tex = SDL_GetNumberProperty(props, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
    max_tex_w_ = static_cast<int32_t>(max_tex);
    max_tex_h_ = static_cast<int32_t>(max_tex);
    SDL_AddEventWatch(convert_pointer_event, renderer_);   // (SDL2's renderer had this built in: see convert_pointer_event)
    // Nearest-neighbor scaling keeps retro pixel art sharp: SDL2 took it from a hint, SDL3 from each texture (set as each is made; SDL3's default is linear)
    return true;
}

void Sdl2dBackend::shutdown() {
    if (renderer_ != nullptr) {
        SDL_RemoveEventWatch(convert_pointer_event, renderer_);
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    window_ = nullptr;
    software_ = false;
    vsync_active_ = false;
    max_tex_w_ = 0;
    max_tex_h_ = 0;
}

bool Sdl2dBackend::supports_render_targets() const noexcept {
    return renderer_ != nullptr;   // every SDL3 renderer supports render targets
}

void Sdl2dBackend::set_logical_size(int32_t w, int32_t h) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderLogicalPresentation(renderer_, w, h, (w > 0 && h > 0) ? SDL_LOGICAL_PRESENTATION_LETTERBOX : SDL_LOGICAL_PRESENTATION_DISABLED);
}

void Sdl2dBackend::get_logical_size(int32_t& w, int32_t& h) const noexcept {
    w = 0;
    h = 0;
    if (renderer_ == nullptr) return;
    SDL_GetRenderLogicalPresentation(renderer_, &w, &h, nullptr);
}

void Sdl2dBackend::get_output_size(int32_t& out_w, int32_t& out_h) const noexcept {
    out_w = 0;
    out_h = 0;
    if (renderer_ == nullptr) return;
    ants::app::sdl::render_output_size(renderer_, &out_w, &out_h);
}

void Sdl2dBackend::get_window_size(int32_t& win_w, int32_t& win_h) const noexcept {
    win_w = 0;
    win_h = 0;
    if (window_ == nullptr) return;
    SDL_GetWindowSize(window_, &win_w, &win_h);
}

void Sdl2dBackend::window_to_logical(float win_x, float win_y, float& log_x, float& log_y) const noexcept {
    if (renderer_ == nullptr) {
        log_x = win_x;
        log_y = win_y;
        return;
    }
    SDL_RenderCoordinatesFromWindow(renderer_, win_x, win_y, &log_x, &log_y);
}

void Sdl2dBackend::logical_to_window(float log_x, float log_y, int32_t& win_x, int32_t& win_y) const noexcept {
    if (renderer_ == nullptr) {
        win_x = static_cast<int32_t>(log_x);
        win_y = static_cast<int32_t>(log_y);
        return;
    }
    float wx = log_x;
    float wy = log_y;
    SDL_RenderCoordinatesToWindow(renderer_, log_x, log_y, &wx, &wy);
    win_x = static_cast<int32_t>(wx);
    win_y = static_cast<int32_t>(wy);
}

TextureHandle Sdl2dBackend::create_texture_rgba(int32_t w, int32_t h, TextureAccess access,
                                                const uint8_t* rgba_pixels, int32_t pitch) {
    if (renderer_ == nullptr || w <= 0 || h <= 0) return TextureHandle{0};
    SDL_Texture* tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, to_sdl_access(access), w, h);
    if (tex == nullptr) {
        last_error_ = SDL_GetError();
        return TextureHandle{0};
    }
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    if (rgba_pixels != nullptr) {
        if (!SDL_UpdateTexture(tex, nullptr, rgba_pixels, pitch > 0 ? pitch : w * 4)) {
            last_error_ = SDL_GetError();
            SDL_DestroyTexture(tex);
            return TextureHandle{0};
        }
    }
    return pack(tex);
}

TextureHandle Sdl2dBackend::create_texture_from_surface(SDL_Surface* surface) {
    if (renderer_ == nullptr || surface == nullptr) return TextureHandle{0};
    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer_, surface);
    if (tex == nullptr) {
        last_error_ = SDL_GetError();
        return TextureHandle{0};
    }
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
    return pack(tex);
}

void Sdl2dBackend::destroy_texture(TextureHandle tex) {
    SDL_Texture* t = unpack(tex);
    if (t != nullptr) SDL_DestroyTexture(t);
}

bool Sdl2dBackend::update_texture_rgba(TextureHandle tex, const uint8_t* rgba_pixels, int32_t pitch) {
    SDL_Texture* t = unpack(tex);
    if (t == nullptr || rgba_pixels == nullptr) return false;
    if (!SDL_UpdateTexture(t, nullptr, rgba_pixels, pitch)) {
        last_error_ = SDL_GetError();
        return false;
    }
    return true;
}

void Sdl2dBackend::set_texture_blend_mode(TextureHandle tex, BlendMode mode) {
    SDL_Texture* t = unpack(tex);
    if (t != nullptr) SDL_SetTextureBlendMode(t, to_sdl_blend(mode));
}

void Sdl2dBackend::set_texture_scale_mode(TextureHandle tex, ScaleMode mode) {
    SDL_Texture* t = unpack(tex);
    if (t != nullptr) SDL_SetTextureScaleMode(t, to_sdl_scale(mode));
}

void Sdl2dBackend::set_texture_color_mod(TextureHandle tex, uint8_t r, uint8_t g, uint8_t b) {
    SDL_Texture* t = unpack(tex);
    if (t != nullptr) SDL_SetTextureColorMod(t, r, g, b);
}

void Sdl2dBackend::set_texture_alpha_mod(TextureHandle tex, uint8_t a) {
    SDL_Texture* t = unpack(tex);
    if (t != nullptr) SDL_SetTextureAlphaMod(t, a);
}

bool Sdl2dBackend::set_render_target(TextureHandle target) {
    if (renderer_ == nullptr) return false;
    if (!SDL_SetRenderTarget(renderer_, unpack(target))) {
        last_error_ = SDL_GetError();
        return false;
    }
    return true;
}

TextureHandle Sdl2dBackend::get_render_target() const noexcept {
    if (renderer_ == nullptr) return TextureHandle{0};
    return pack(SDL_GetRenderTarget(renderer_));
}

void Sdl2dBackend::set_clip_rect(const SDL_Rect* rect) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderClipRect(renderer_, rect);
}

bool Sdl2dBackend::is_clip_enabled() const noexcept {
    return renderer_ != nullptr && SDL_RenderClipEnabled(renderer_) == true;
}

SDL_Rect Sdl2dBackend::get_clip_rect() const noexcept {
    SDL_Rect r{0, 0, 0, 0};
    if (renderer_ != nullptr) SDL_GetRenderClipRect(renderer_, &r);
    return r;
}

void Sdl2dBackend::clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawColor(renderer_, r, g, b, a);
    SDL_RenderClear(renderer_);
}

void Sdl2dBackend::fill_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawBlendMode(renderer_, to_sdl_blend(blend));
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    const SDL_FRect f = to_frect(rect);
    SDL_RenderFillRect(renderer_, &f);
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::draw_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawBlendMode(renderer_, to_sdl_blend(blend));
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    const SDL_FRect f = to_frect(rect);
    SDL_RenderRect(renderer_, &f);
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, Color4u8 color, BlendMode blend) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawBlendMode(renderer_, to_sdl_blend(blend));
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    // SDL2's line: Bresenham's points, both ends drawn (SDL2's default line method). SDL3's SDL_RenderLine, whatever SDL_HINT_RENDER_LINE_METHOD says,
    // draws a diagonal two pixels thick; the OpenGL backend and every picture of the game expect SDL2's (test_gl2d_parity)
    std::vector<SDL_FPoint> points;
    const int32_t dx = x2 > x1 ? x2 - x1 : x1 - x2;
    const int32_t dy = y2 > y1 ? y2 - y1 : y1 - y2;
    const int32_t sx = x1 < x2 ? 1 : -1;
    const int32_t sy = y1 < y2 ? 1 : -1;
    points.reserve(static_cast<size_t>(std::max(dx, dy)) + 1u);
    int32_t err = dx - dy;
    int32_t x = x1;
    int32_t y = y1;
    for (;;) {
        points.push_back(SDL_FPoint{static_cast<float>(x), static_cast<float>(y)});
        if (x == x2 && y == y2) break;
        const int32_t e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 < dx) { err += dx; y += sy; }
    }
    SDL_RenderPoints(renderer_, points.data(), static_cast<int>(points.size()));
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::draw_point(int32_t x, int32_t y, Color4u8 color, BlendMode blend) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawBlendMode(renderer_, to_sdl_blend(blend));
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderPoint(renderer_, static_cast<float>(x), static_cast<float>(y));
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::copy(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst) {
    if (renderer_ == nullptr) return;
    SDL_Texture* t = unpack(tex);
    if (t == nullptr) return;
    const SDL_FRect fs = src ? to_frect(*src) : SDL_FRect{};
    const SDL_FRect fd = dst ? to_frect(*dst) : SDL_FRect{};
    SDL_RenderTexture(renderer_, t, src ? &fs : nullptr, dst ? &fd : nullptr);
}

void Sdl2dBackend::copy_f(TextureHandle tex, const SDL_Rect* src, const SDL_FRect* dst) {
    if (renderer_ == nullptr) return;
    SDL_Texture* t = unpack(tex);
    if (t == nullptr) return;
    const SDL_FRect fs = src ? to_frect(*src) : SDL_FRect{};
    SDL_RenderTexture(renderer_, t, src ? &fs : nullptr, dst);
}

bool Sdl2dBackend::read_pixels_rgba(const SDL_Rect* area, uint8_t* out_rgba, int32_t pitch) {
    if (renderer_ == nullptr || out_rgba == nullptr) return false;
    if (!sdl::read_pixels_rgba32(renderer_, area, out_rgba, pitch)) {
        last_error_ = SDL_GetError();
        return false;
    }
    return true;
}

void Sdl2dBackend::present() {
    if (renderer_ != nullptr) SDL_RenderPresent(renderer_);
}

}  // namespace ants::app
