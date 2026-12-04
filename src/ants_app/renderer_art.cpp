// The HUD art on the screen (hud_art.hpp; docs/VIEW_AND_HUD.md, "HUD art"): the sheet of the output's scale is a texture, and each piece is a copy of a part of it into its rectangle of the picture.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <vector>

#include "ants_app/canvas_layout.hpp"
#include "ants_app/hud_art.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_app/renderer.hpp"

namespace ants::app {

void Renderer::drop_art_textures() {
    for (TextureHandle& t : art_textures_) {
        if (t && backend_) backend_->destroy_texture(t);
        t = TextureHandle{};
    }
    art_failed_.fill(false);
    art_generation_ = 0;
    if (backend_) {
        for (auto& pair : png_textures_) {
            if (pair.second.texture) backend_->destroy_texture(pair.second.texture);
        }
    }
    png_textures_.clear();
}

size_t Renderer::art_textures() const noexcept {
    size_t n = 0;
    for (const TextureHandle& t : art_textures_) n += t ? 1u : 0u;
    return n;
}

// How many device pixels one canvas pixel is: the window's output against the canvas, with the arithmetic of the screenshot (CanvasLayout::fit); 1 when there is no output to measure
int32_t Renderer::art_scale_for_output(double* out) const {
    double scale = 1.0;
    if (backend_) {
        int32_t out_w = 0;
        int32_t out_h = 0;
        backend_->get_output_size(out_w, out_h);
        if (out_w > 0 && out_h > 0) {
            const CanvasFit fit = CanvasLayout{canvas_w_, canvas_h_}.fit(out_w, out_h);
            if (fit.scale > 0.0) scale = fit.scale;
        }
    }
    if (out != nullptr) *out = scale;
    return hud_art::Art::scale_for(scale);
}

double Renderer::output_scale() const {
    double scale = 1.0;
    art_scale_for_output(&scale);
    return scale;
}

int32_t Renderer::art_scale_now() const {
    return art_scale_for_output(nullptr);
}

// The texture of a sheet: read and decoded from its file once (the pixels are not kept: the card has them), made static with the alpha blend. Invalid when the file cannot be read or decoded, or the device cannot make the texture (nothing is drawn then: Application::check_hud_art gives the HUD the original's art)
TextureHandle Renderer::art_texture(const hud_art::Art& art, int32_t scale, int32_t sheet) {
    if (art_generation_ != art.generation()) {
        drop_art_textures();
        art_generation_ = art.generation();
    }
    const size_t at = static_cast<size_t>(scale - 1) + (sheet == 0 ? 0u : 3u);
    TextureHandle& slot = art_textures_[at];
    if (slot) return slot;
    if (art_failed_[at]) return TextureHandle{};
    art_failed_[at] = true;                                                    // (until it works: a sheet that fails is not read again at every piece of every frame)
    const std::string& file = art.sheet_file(scale, sheet);
    DecodedImage image;
    if (!art.sheet_pixels(scale, image, sheet)) {
        std::cerr << "[Renderer] The HUD art's sheet " << file << " cannot be read" << std::endl;
        return TextureHandle{};
    }
    if (art_texture_limit_ > 0 && (image.width > art_texture_limit_ || image.height > art_texture_limit_)) {
        std::cerr << "[Renderer] The HUD art's sheet " << file << " is larger than a texture of this device" << std::endl;
        return TextureHandle{};
    }
    const TextureHandle tex = backend_->create_texture_rgba(image.width, image.height, TextureAccess::Static, image.rgba.data(), image.width * 4);
    if (!tex) {
        std::cerr << "[Renderer] The HUD art's sheet " << file << " cannot be made a texture: " << backend_->last_error() << std::endl;
        return TextureHandle{};
    }
    art_failed_[at] = false;
    backend_->set_texture_blend_mode(tex, BlendMode::Blend);
    slot = tex;
    return tex;
}

bool Renderer::preload_art(const hud_art::Art& art) {
    if (!backend_ || !art.loaded()) return false;
    const int32_t scale = art_scale_for_output(nullptr);
    return static_cast<bool>(art_texture(art, scale)) && (!art.has_second_sheet() || static_cast<bool>(art_texture(art, scale, 1)));
}

void Renderer::draw_art(const hud_art::Art& art, int32_t sprite, int32_t x, int32_t y, int32_t w, int32_t h, int32_t sx, int32_t sy, int32_t sw, int32_t sh) {
    if (!backend_ || !art.loaded() || w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return;
    const hud_art::Sprite* s = art.sprite_at(sprite);
    if (s == nullptr || sx < 0 || sy < 0 || sx + sw > s->w || sy + sh > s->h) return;
    double output = 1.0;
    int32_t scale = art_scale_for_output(&output);
    if (art_scale_override_ > 0) scale = art_scale_override_;                 // (the countdown card: the sheet of its own unit)
    const TextureHandle tex = art_texture(art, scale, s->sheet);
    if (!tex) return;
    // The sheet is as fine as the output or finer: a copy at the same scale is exact (nearest), a scaled one is filtered so that it does not shimmer. With a sheet of its own choice the copy is
    // exact when a sheet pixel lands on one device pixel (the width that the piece is drawn at, in device pixels, is the width it has in the sheet)
    const bool exact = art_scale_override_ > 0 ? std::fabs(static_cast<double>(w) * output - static_cast<double>(sw) * static_cast<double>(scale)) < 0.02 * static_cast<double>(sw) * static_cast<double>(scale)
                                               : std::fabs(output - static_cast<double>(scale)) < 1e-6;
    backend_->set_texture_scale_mode(tex, exact ? ScaleMode::Nearest : ScaleMode::Linear);
    const SDL_Rect src = {(s->sheet_x + sx) * scale, (s->sheet_y + sy) * scale, sw * scale, sh * scale};
    const SDL_Rect dst = placed(x, y, w, h);
    copy_scaled(tex, &src, &dst);                                                              // (the sheet is shared: a see-through copy puts its opacity back)
}

const Renderer::CachedPngTexture* Renderer::load_png_texture(const std::string& path) {
    if (!backend_ || path.empty()) return nullptr;
    auto it = png_textures_.find(path);
    if (it != png_textures_.end()) {
        return it->second.failed ? nullptr : &it->second;
    }

    CachedPngTexture entry{};
    entry.failed = true;

    std::string resolved = path;
    std::ifstream in(resolved, std::ios::binary | std::ios::ate);
    if (!in && !data_root_.empty()) {
        resolved = data_root_ + path;
        in.open(resolved, std::ios::binary | std::ios::ate);
    }
    if (!in) {
        png_textures_.emplace(path, entry);
        return nullptr;
    }

    const std::streamsize size = in.tellg();
    if (size <= 0 || size > 32 * 1024 * 1024) {
        png_textures_.emplace(path, entry);
        return nullptr;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) {
        png_textures_.emplace(path, entry);
        return nullptr;
    }

    DecodedImage image;
    if (!decode_png_rgba(bytes.data(), bytes.size(), image) || image.width <= 0 || image.height <= 0) {
        png_textures_.emplace(path, entry);
        return nullptr;
    }

    const TextureHandle tex = backend_->create_texture_rgba(
        image.width, image.height, TextureAccess::Static, image.rgba.data(), image.width * 4);
    if (!tex) {
        png_textures_.emplace(path, entry);
        return nullptr;
    }

    backend_->set_texture_blend_mode(tex, BlendMode::Blend);
    backend_->set_texture_scale_mode(tex, ScaleMode::Linear);
    entry.texture = tex;
    entry.w = image.width;
    entry.h = image.height;
    entry.failed = false;
    auto inserted = png_textures_.emplace(path, entry);
    return &inserted.first->second;
}

bool Renderer::query_png_size(const std::string& path, int32_t& out_w, int32_t& out_h) {
    const CachedPngTexture* entry = load_png_texture(path);
    if (entry == nullptr) {
        out_w = 0;
        out_h = 0;
        return false;
    }
    out_w = entry->w;
    out_h = entry->h;
    return true;
}

bool Renderer::draw_png_file(const std::string& path,
                             int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                             int32_t sx, int32_t sy, int32_t sw, int32_t sh) {
    if (!backend_ || dw <= 0 || dh <= 0) return false;
    const CachedPngTexture* entry = load_png_texture(path);
    if (entry == nullptr || !entry->texture) return false;

    const int32_t use_sw = (sw > 0) ? std::min(sw, entry->w - std::clamp(sx, 0, entry->w)) : entry->w;
    const int32_t use_sh = (sh > 0) ? std::min(sh, entry->h - std::clamp(sy, 0, entry->h)) : entry->h;
    const int32_t use_sx = (sw > 0) ? std::clamp(sx, 0, std::max(0, entry->w - 1)) : 0;
    const int32_t use_sy = (sh > 0) ? std::clamp(sy, 0, std::max(0, entry->h - 1)) : 0;
    if (use_sw <= 0 || use_sh <= 0) return false;

    backend_->set_texture_scale_mode(entry->texture, ScaleMode::Linear);
    const SDL_Rect src{use_sx, use_sy, use_sw, use_sh};
    const SDL_Rect dst = placed(dx, dy, dw, dh);
    copy_scaled(entry->texture, &src, &dst);
    return true;
}

}  // namespace ants::app
