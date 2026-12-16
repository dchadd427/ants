// Sdl2dBackend: thin IRenderBackend2D implementation delegating directly to SDL_Renderer.
// Preserves exact existing SDL2 behavior for --headless, SDL_VIDEODRIVER=dummy, pixel-parity tests, and fallback.

#include "ants_app/render_backend.hpp"

#include <cstdint>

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
    return mode == ScaleMode::Linear ? SDL_ScaleModeLinear : SDL_ScaleModeNearest;
}

int to_sdl_access(TextureAccess access) noexcept {
    switch (access) {
        case TextureAccess::Streaming: return SDL_TEXTUREACCESS_STREAMING;
        case TextureAccess::Target:    return SDL_TEXTUREACCESS_TARGET;
        case TextureAccess::Static:
        default:                       return SDL_TEXTUREACCESS_STATIC;
    }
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

    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (renderer_ == nullptr) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
        if (renderer_ == nullptr) {
            last_error_ = SDL_GetError();
            return false;
        }
    }

    SDL_RendererInfo info{};
    if (SDL_GetRendererInfo(renderer_, &info) == 0) {
        software_ = (info.flags & SDL_RENDERER_SOFTWARE) != 0;
        vsync_active_ = (info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
        max_tex_w_ = info.max_texture_width;
        max_tex_h_ = info.max_texture_height;
    } else {
        software_ = false;
        vsync_active_ = false;
        max_tex_w_ = 0;
        max_tex_h_ = 0;
    }

    // Nearest-neighbor scaling keeps retro pixel art sharp when scaled
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    return true;
}

void Sdl2dBackend::shutdown() {
    if (renderer_ != nullptr) {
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
    return renderer_ != nullptr && SDL_RenderTargetSupported(renderer_) == SDL_TRUE;
}

void Sdl2dBackend::set_logical_size(int32_t w, int32_t h) {
    if (renderer_ == nullptr) return;
    SDL_RenderSetLogicalSize(renderer_, w, h);
}

void Sdl2dBackend::get_logical_size(int32_t& w, int32_t& h) const noexcept {
    w = 0;
    h = 0;
    if (renderer_ == nullptr) return;
    SDL_RenderGetLogicalSize(renderer_, &w, &h);
}

void Sdl2dBackend::get_output_size(int32_t& out_w, int32_t& out_h) const noexcept {
    out_w = 0;
    out_h = 0;
    if (renderer_ == nullptr) return;
    SDL_GetRendererOutputSize(renderer_, &out_w, &out_h);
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
    SDL_RenderWindowToLogical(renderer_, static_cast<int>(win_x), static_cast<int>(win_y), &log_x, &log_y);
}

void Sdl2dBackend::logical_to_window(float log_x, float log_y, int32_t& win_x, int32_t& win_y) const noexcept {
    if (renderer_ == nullptr) {
        win_x = static_cast<int32_t>(log_x);
        win_y = static_cast<int32_t>(log_y);
        return;
    }
    int wx = static_cast<int>(log_x);
    int wy = static_cast<int>(log_y);
    SDL_RenderLogicalToWindow(renderer_, log_x, log_y, &wx, &wy);
    win_x = wx;
    win_y = wy;
}

TextureHandle Sdl2dBackend::create_texture_rgba(int32_t w, int32_t h, TextureAccess access,
                                                const uint8_t* rgba_pixels, int32_t pitch) {
    if (renderer_ == nullptr || w <= 0 || h <= 0) return TextureHandle{0};
    SDL_Texture* tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, to_sdl_access(access), w, h);
    if (tex == nullptr) {
        last_error_ = SDL_GetError();
        return TextureHandle{0};
    }
    if (rgba_pixels != nullptr) {
        if (SDL_UpdateTexture(tex, nullptr, rgba_pixels, pitch > 0 ? pitch : w * 4) != 0) {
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
    return pack(tex);
}

void Sdl2dBackend::destroy_texture(TextureHandle tex) {
    SDL_Texture* t = unpack(tex);
    if (t != nullptr) SDL_DestroyTexture(t);
}

bool Sdl2dBackend::update_texture_rgba(TextureHandle tex, const uint8_t* rgba_pixels, int32_t pitch) {
    SDL_Texture* t = unpack(tex);
    if (t == nullptr || rgba_pixels == nullptr) return false;
    if (SDL_UpdateTexture(t, nullptr, rgba_pixels, pitch) != 0) {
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
    if (SDL_SetRenderTarget(renderer_, unpack(target)) != 0) {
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
    SDL_RenderSetClipRect(renderer_, rect);
}

bool Sdl2dBackend::is_clip_enabled() const noexcept {
    return renderer_ != nullptr && SDL_RenderIsClipEnabled(renderer_) == SDL_TRUE;
}

SDL_Rect Sdl2dBackend::get_clip_rect() const noexcept {
    SDL_Rect r{0, 0, 0, 0};
    if (renderer_ != nullptr) SDL_RenderGetClipRect(renderer_, &r);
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
    SDL_RenderFillRect(renderer_, &rect);
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::draw_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawBlendMode(renderer_, to_sdl_blend(blend));
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderDrawRect(renderer_, &rect);
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, Color4u8 color, BlendMode blend) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawBlendMode(renderer_, to_sdl_blend(blend));
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderDrawLine(renderer_, x1, y1, x2, y2);
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::draw_point(int32_t x, int32_t y, Color4u8 color, BlendMode blend) {
    if (renderer_ == nullptr) return;
    SDL_SetRenderDrawBlendMode(renderer_, to_sdl_blend(blend));
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderDrawPoint(renderer_, x, y);
    if (blend != BlendMode::None) SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
}

void Sdl2dBackend::copy(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst) {
    if (renderer_ == nullptr) return;
    SDL_Texture* t = unpack(tex);
    if (t == nullptr) return;
    SDL_RenderCopy(renderer_, t, src, dst);
}

void Sdl2dBackend::copy_f(TextureHandle tex, const SDL_Rect* src, const SDL_FRect* dst) {
    if (renderer_ == nullptr) return;
    SDL_Texture* t = unpack(tex);
    if (t == nullptr) return;
    SDL_RenderCopyF(renderer_, t, src, dst);
}

bool Sdl2dBackend::read_pixels_rgba(const SDL_Rect* area, uint8_t* out_rgba, int32_t pitch) {
    if (renderer_ == nullptr || out_rgba == nullptr) return false;
    if (SDL_RenderReadPixels(renderer_, area, SDL_PIXELFORMAT_RGBA32, out_rgba, pitch) != 0) {
        last_error_ = SDL_GetError();
        return false;
    }
    return true;
}

void Sdl2dBackend::present() {
    if (renderer_ != nullptr) SDL_RenderPresent(renderer_);
}

}  // namespace ants::app
