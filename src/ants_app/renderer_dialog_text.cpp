// Dialog body text (renderer.hpp, dialog_text_ready): Libre Baskerville (assets/fonts/), drawn like the rest of the text (opened at twice the size, halved into the canvas by
// the linear filter) with a pale edge one pixel below and right of the letters, as if they were pressed into the clay. A text with a letter that this face lacks (a nickname in Cyrillic: the face has Latin only)
// is drawn in the game's own face (face_font), whole, with no pale edge, and measured in it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <vector>

#include "ants_app/renderer.hpp"

namespace ants::app {

#ifdef ANTS_ENABLE_SDL_TTF

namespace {
constexpr size_t kMaxDialogLines = 192u;     // the pictures of lines kept (evicts oldest half by frame age when full)
constexpr size_t kMaxWidthCacheEntries = 1024u;

// Whether a face draws every letter of a text (UTF-8). The windows' face has Latin only, and a nickname may be Cyrillic: a letter that a face lacks is drawn as its box, which is no letter.
// A letter beyond the first 65,536 or a text that is no UTF-8 counts as lacking.
bool face_draws_all(TTF_Font* font, const std::string& text) {
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        uint32_t cp = 0;
        size_t n = 0;
        if (lead < 0x80) { cp = lead; n = 1; }
        else if ((lead & 0xE0) == 0xC0) { cp = lead & 0x1Fu; n = 2; }
        else if ((lead & 0xF0) == 0xE0) { cp = lead & 0x0Fu; n = 3; }
        else return false;
        if (i + n > text.size()) return false;
        for (size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
        if (cp >= 0x20 && !TTF_FontHasGlyph(font, static_cast<Uint32>(cp))) return false;
        i += n;
    }
    return true;
}
}

void Renderer::set_dialog_font_path(const std::string& path) {
    if (path == dialog_path_) return;
    dialog_path_ = path;
    dialog_face_ok_ = -1;
    drop_dialog_fonts();
}

void Renderer::drop_dialog_fonts() {
    if (backend_) {
        for (auto& pair : dialog_cache_) {
            if (pair.second.texture) backend_->destroy_texture(pair.second.texture);
        }
    }
    dialog_cache_.clear();
    for (auto& pair : dialog_fonts_) {
        if (pair.second) TTF_CloseFont(pair.second);
    }
    dialog_fonts_.clear();
    if (backend_) {
        for (auto& pair : face_cache_) {
            if (pair.second.texture) backend_->destroy_texture(pair.second.texture);
        }
    }
    face_cache_.clear();
    for (auto& pair : face_fonts_) {
        if (pair.second) TTF_CloseFont(pair.second);
    }
    face_fonts_.clear();
    text_width_cache_.clear();
}

void Renderer::evict_oldest_half_text_cache(std::unordered_map<std::string, CachedTextEntry>& cache) {
    const size_t n = cache.size();
    if (n <= 1u) return;
    std::vector<uint32_t> frames;
    frames.reserve(n);
    for (const auto& pair : cache) frames.push_back(pair.second.last_frame);
    const size_t cut_idx = n / 2u;
    std::nth_element(frames.begin(), frames.begin() + static_cast<std::ptrdiff_t>(cut_idx), frames.end());
    const uint32_t cutoff = frames[cut_idx];
    size_t removed = 0u;
    for (auto it = cache.begin(); it != cache.end() && removed < cut_idx;) {
        if (it->second.last_frame <= cutoff) {
            if (backend_ && it->second.texture) backend_->destroy_texture(it->second.texture);
            it = cache.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
}

TTF_Font* Renderer::dialog_font(int32_t em_tenths) const {
    if (!ttf_initialized_ || dialog_path_.empty() || dialog_face_ok_ == 0 || em_tenths <= 0) return nullptr;
    const auto it = dialog_fonts_.find(em_tenths);
    if (it != dialog_fonts_.end()) return it->second;
    TTF_Font* font = TTF_OpenFont(dialog_path_.c_str(), static_cast<float>(std::max(2, static_cast<int>(std::lround(em_tenths * 2.0 / 10.0)))));
    if (font == nullptr) {
        if (dialog_face_ok_ < 0) {
            dialog_face_ok_ = 0;
            std::cerr << "[Renderer] The windows' face " << dialog_path_ << " cannot be opened: the original's text is drawn" << std::endl;
        }
        return nullptr;
    }
    dialog_face_ok_ = 1;
    dialog_fonts_[em_tenths] = font;
    return font;
}

bool Renderer::dialog_text_ready() const {
    return dialog_font(200) != nullptr;
}

int32_t Renderer::dialog_text_width(const std::string& text, int32_t em_tenths) const {
    if (text.empty()) return 0;
    TTF_Font* font = dialog_font(em_tenths);
    if (font == nullptr) return 0;
    const TextWidthKey key{text, 1000000 + em_tenths};
    const auto it = text_width_cache_.find(key);
    if (it != text_width_cache_.end()) return it->second;
    int32_t logical_w = 0;
    if (!face_draws_all(font, text) && face_font(em_tenths) != nullptr) {
        logical_w = face_text_width(text, em_tenths);       // (a name in letters that the windows' face lacks: the game's face, which has them)
    } else {
        int w = 0, h = 0;
        if (!TTF_GetStringSize(font, text.c_str(), 0, &w, &h)) return 0;
        logical_w = (w + 1) / 2;
    }
    if (text_width_cache_.size() >= kMaxWidthCacheEntries) text_width_cache_.clear();
    text_width_cache_.emplace(key, logical_w);
    return logical_w;
}

void Renderer::draw_dialog_text(const std::string& text, int32_t x, int32_t baseline, ants::assets::ColorRGBA color, int32_t em_tenths) {
    if (!backend_ || text.empty()) return;
    TTF_Font* font = dialog_font(em_tenths);
    if (font == nullptr) return;
    if (!face_draws_all(font, text) && face_font(em_tenths) != nullptr) { draw_face_text(text, x, baseline, color, em_tenths); return; }       // (as dialog_text_width)
    const int32_t top = baseline - (TTF_GetFontAscent(font) + 1) / 2;
    // the ink is drawn three times, a third of a pixel apart, which thickens the thin strokes of the face by about that much (the drawn lettering has a stroke of 0.03 em round it)
    const auto draw = [&](ants::assets::ColorRGBA c, float dx, float dy) {
        const uint8_t eff_alpha = scaled_alpha(c.a);
        if (eff_alpha == 0u) return;
        const std::string key = text + '\x1f' + std::to_string(em_tenths) + ':' + std::to_string((static_cast<uint32_t>(c.r) << 16) | (static_cast<uint32_t>(c.g) << 8) | c.b);
        auto it = dialog_cache_.find(key);
        if (it == dialog_cache_.end()) {
            if (dialog_cache_.size() >= kMaxDialogLines) {
                evict_oldest_half_text_cache(dialog_cache_);
            }
            SDL_Surface* surf = TTF_RenderText_Blended(font, text.c_str(), 0, SDL_Color{c.r, c.g, c.b, 255});
            if (surf == nullptr) return;
            const TextureHandle tex = backend_->create_texture_from_surface(surf);
            const int32_t lw = (surf->w + 1) / 2;
            const int32_t lh = (surf->h + 1) / 2;
            SDL_DestroySurface(surf);
            if (!tex) return;
            backend_->set_texture_scale_mode(tex, ScaleMode::Linear);
            backend_->set_texture_blend_mode(tex, BlendMode::Blend);
            it = dialog_cache_.emplace(key, CachedTextEntry{tex, lw, lh, text_frame_counter_}).first;
        } else {
            it->second.last_frame = text_frame_counter_;
        }
        const SDL_Rect at = placed(x, top, it->second.width, it->second.height);
        const SDL_FRect dst{static_cast<float>(at.x) + dx, static_cast<float>(at.y) + dy, static_cast<float>(at.w), static_cast<float>(at.h)};
        backend_->set_texture_alpha_mod(it->second.texture, eff_alpha);
        backend_->copy_f(it->second.texture, nullptr, &dst);
    };
    draw(ants::assets::ColorRGBA{255, 196, 147, 46}, 1.0f, 1.0f);
    draw(color, 0.0f, 0.0f);
    draw(color, 0.35f, 0.0f);
    draw(color, 0.0f, 0.35f);
}

// The game's own face at any size (renderer.hpp, face_text_ready): the face of draw_text opened at twice the size and halved into the canvas, as the dialog's face is, without its pale edge
TTF_Font* Renderer::face_font(int32_t em_tenths) const {
    if (!ttf_initialized_ || ttf_path_.empty() || em_tenths <= 0) return nullptr;
    const auto it = face_fonts_.find(em_tenths);
    if (it != face_fonts_.end()) return it->second;
    TTF_Font* font = TTF_OpenFont(ttf_path_.c_str(), static_cast<float>(std::max(2, static_cast<int>(std::lround(em_tenths * 2.0 / 10.0)))));
    face_fonts_[em_tenths] = font;
    return font;
}

bool Renderer::face_text_ready() const {
    return face_font(200) != nullptr;
}

int32_t Renderer::face_text_width(const std::string& text, int32_t em_tenths) const {
    if (text.empty()) return 0;
    TTF_Font* font = face_font(em_tenths);
    if (font == nullptr) return 0;
    const TextWidthKey key{text, em_tenths};
    const auto it = text_width_cache_.find(key);
    if (it != text_width_cache_.end()) return it->second;
    int w = 0, h = 0;
    if (!TTF_GetStringSize(font, text.c_str(), 0, &w, &h)) return 0;
    const int32_t logical_w = (w + 1) / 2;
    if (text_width_cache_.size() >= kMaxWidthCacheEntries) text_width_cache_.clear();
    text_width_cache_.emplace(key, logical_w);
    return logical_w;
}

void Renderer::draw_face_text(const std::string& text, int32_t x, int32_t baseline, ants::assets::ColorRGBA color, int32_t em_tenths) {
    if (!backend_ || text.empty()) return;
    const uint8_t eff_alpha = scaled_alpha(color.a);
    if (eff_alpha == 0u) return;
    TTF_Font* font = face_font(em_tenths);
    if (font == nullptr) return;
    const std::string key = text + '\x1f' + std::to_string(em_tenths) + ':' + std::to_string((static_cast<uint32_t>(color.r) << 16) | (static_cast<uint32_t>(color.g) << 8) | color.b);
    auto it = face_cache_.find(key);
    if (it == face_cache_.end()) {
        if (face_cache_.size() >= kMaxDialogLines) {
            evict_oldest_half_text_cache(face_cache_);
        }
        SDL_Surface* surf = TTF_RenderText_Blended(font, text.c_str(), 0, SDL_Color{color.r, color.g, color.b, 255});
        if (surf == nullptr) return;
        const TextureHandle tex = backend_->create_texture_from_surface(surf);
        const int32_t lw = (surf->w + 1) / 2;
        const int32_t lh = (surf->h + 1) / 2;
        SDL_DestroySurface(surf);
        if (!tex) return;
        backend_->set_texture_scale_mode(tex, ScaleMode::Linear);
        backend_->set_texture_blend_mode(tex, BlendMode::Blend);
        it = face_cache_.emplace(key, CachedTextEntry{tex, lw, lh, text_frame_counter_}).first;
    } else {
        it->second.last_frame = text_frame_counter_;
    }
    const int32_t top = baseline - (TTF_GetFontAscent(font) + 1) / 2;
    const SDL_Rect dst = placed(x, top, it->second.width, it->second.height);
    backend_->set_texture_alpha_mod(it->second.texture, eff_alpha);
    backend_->copy(it->second.texture, nullptr, &dst);
}

#else

void Renderer::set_dialog_font_path(const std::string& path) { dialog_path_ = path; }
bool Renderer::dialog_text_ready() const { return false; }
int32_t Renderer::dialog_text_width(const std::string&, int32_t) const { return 0; }
void Renderer::draw_dialog_text(const std::string&, int32_t, int32_t, ants::assets::ColorRGBA, int32_t) {}
bool Renderer::face_text_ready() const { return false; }
int32_t Renderer::face_text_width(const std::string&, int32_t) const { return 0; }
void Renderer::draw_face_text(const std::string&, int32_t, int32_t, ants::assets::ColorRGBA, int32_t) {}

#endif

}  // namespace ants::app
