// The HUD art on the screen (hud_art.hpp; docs/VIEW_AND_HUD.md, "HUD art"): the sheet of the output's scale is a texture, and each piece is a copy of a part of it into its rectangle of the picture.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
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

namespace {

struct PngFileStamp {
    std::string resolved;
    uint64_t size{0};
    int64_t mtime_ns{0};
    bool exists{false};
};

PngFileStamp probe_png_file(const std::string& path, const std::string& data_root) {
    namespace fs = std::filesystem;
    auto probe_one = [](const std::string& candidate, PngFileStamp& out) -> bool {
        std::error_code ec;
        const fs::path p(candidate);
        const fs::file_status st = fs::status(p, ec);
        if (ec || !fs::is_regular_file(st)) return false;
        const uintmax_t sz = fs::file_size(p, ec);
        if (ec) return false;
        const auto mtime = fs::last_write_time(p, ec);
        out.resolved = candidate;
        out.size = static_cast<uint64_t>(sz);
        out.mtime_ns = ec ? 0 : static_cast<int64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(mtime.time_since_epoch()).count());
        out.exists = true;
        return true;
    };
    PngFileStamp stamp{};
    if (probe_one(path, stamp)) return stamp;
    if (!data_root.empty()) {
        probe_one(data_root + path, stamp);
    }
    return stamp;
}

constexpr size_t kMaxFailedPngEntries = 128;

}  // namespace

size_t Renderer::png_texture_count() const noexcept {
    size_t n = 0;
    for (const auto& pair : png_textures_) {
        if (!pair.second.failed && pair.second.texture) ++n;
    }
    return n;
}

void Renderer::invalidate_png_texture(const std::string& path) {
    if (path.empty()) return;
    auto it = png_textures_.find(path);
    if (it == png_textures_.end()) return;
    if (it->second.texture && backend_) {
        backend_->destroy_texture(it->second.texture);
    }
    png_textures_.erase(it);
}

void Renderer::evict_png_textures_if_needed() {
    size_t loaded_count = 0;
    size_t failed_count = 0;
    for (const auto& pair : png_textures_) {
        if (!pair.second.failed && pair.second.texture) {
            ++loaded_count;
        } else {
            ++failed_count;
        }
    }
    while (loaded_count > kMaxPngTextures) {
        auto victim = png_textures_.end();
        for (auto it = png_textures_.begin(); it != png_textures_.end(); ++it) {
            if (it->second.failed || !it->second.texture) continue;
            if (victim == png_textures_.end() || it->second.last_used < victim->second.last_used) {
                victim = it;
            }
        }
        if (victim == png_textures_.end()) break;
        if (victim->second.texture && backend_) {
            backend_->destroy_texture(victim->second.texture);
        }
        png_textures_.erase(victim);
        --loaded_count;
    }
    while (failed_count > kMaxFailedPngEntries) {
        auto victim = png_textures_.end();
        for (auto it = png_textures_.begin(); it != png_textures_.end(); ++it) {
            if (!it->second.failed) continue;
            if (victim == png_textures_.end() || it->second.last_used < victim->second.last_used) {
                victim = it;
            }
        }
        if (victim == png_textures_.end()) break;
        png_textures_.erase(victim);
        --failed_count;
    }
}

Renderer::CachedPngTexture* Renderer::load_png_texture(const std::string& path) {
    if (!backend_ || path.empty()) return nullptr;
    auto it = png_textures_.find(path);
    if (it != png_textures_.end()) {
        if (!it->second.failed && it->second.texture) {
            it->second.last_used = ++png_texture_tick_;
            return &it->second;
        }
        // Retry automatically if a previously missing/unreadable file now exists or has changed on disk.
        const PngFileStamp probe = probe_png_file(path, data_root_);
        if (!probe.exists ||
            (it->second.file_size != 0u &&
             probe.size == it->second.file_size &&
             probe.mtime_ns == it->second.file_mtime_ns)) {
            it->second.last_used = ++png_texture_tick_;
            return nullptr;
        }
        png_textures_.erase(it);
    }

    const PngFileStamp stamp = probe_png_file(path, data_root_);
    CachedPngTexture entry{};
    entry.failed = true;
    entry.last_used = ++png_texture_tick_;
    entry.file_size = stamp.exists ? stamp.size : 0u;
    entry.file_mtime_ns = stamp.exists ? stamp.mtime_ns : 0;

    if (!stamp.exists || stamp.size == 0u || stamp.size > 32u * 1024u * 1024u) {
        png_textures_.emplace(path, entry);
        evict_png_textures_if_needed();
        return nullptr;
    }

    std::ifstream in(std::filesystem::path(stamp.resolved), std::ios::binary);
    if (!in) {
        png_textures_.emplace(path, entry);
        evict_png_textures_if_needed();
        return nullptr;
    }

    std::vector<uint8_t> bytes(static_cast<size_t>(stamp.size));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        png_textures_.emplace(path, entry);
        evict_png_textures_if_needed();
        return nullptr;
    }

    DecodedImage image;
    if (!decode_png_rgba(bytes.data(), bytes.size(), image) || image.width <= 0 || image.height <= 0) {
        png_textures_.emplace(path, entry);
        evict_png_textures_if_needed();
        return nullptr;
    }

    const TextureHandle tex = backend_->create_texture_rgba(
        image.width, image.height, TextureAccess::Static, image.rgba.data(), image.width * 4);
    if (!tex) {
        png_textures_.emplace(path, entry);
        evict_png_textures_if_needed();
        return nullptr;
    }

    backend_->set_texture_blend_mode(tex, BlendMode::Blend);
    backend_->set_texture_scale_mode(tex, ScaleMode::Linear);
    entry.texture = tex;
    entry.w = image.width;
    entry.h = image.height;
    entry.failed = false;
    auto inserted = png_textures_.emplace(path, entry);
    evict_png_textures_if_needed();
    // Re-lookup not strictly required (unordered_map erase of other elements never invalidates iterators),
    // and newly inserted entry has the highest last_used so it is never evicted.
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
    CachedPngTexture* entry = load_png_texture(path);
    if (entry == nullptr || !entry->texture) return false;

    const bool full_image = (sw <= 0 && sh <= 0);
    if (full_image && !entry->mipmaps) {
        backend_->set_texture_mipmaps(entry->texture, true);
        entry->mipmaps = true;
    }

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

namespace {

inline float smoothstep01(float edge0, float edge1, float x) noexcept {
    if (edge0 == edge1) return x < edge0 ? 0.0f : 1.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline uint8_t to_u8_clamped(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(v * 255.0f)), 0, 255));
}

}  // namespace

std::vector<uint8_t> Renderer::build_particle_atlas_rgba() {
    constexpr int32_t kTile = kParticleAtlasTileSize;
    constexpr int32_t kWidth = kParticleAtlasWidth;
    constexpr int32_t kHeight = kParticleAtlasHeight;
    constexpr float kCenter = 0.5f * static_cast<float>(kTile - 1);
    constexpr float kInvRadius = 1.0f / 29.0f;  // Leaves a guaranteed 2-px zero-alpha border inside each 64x64 tile.

    std::vector<uint8_t> rgba(static_cast<size_t>(kWidth) * static_cast<size_t>(kHeight) * 4u, 0u);

    auto write_px = [&](int32_t slot, int32_t tx, int32_t ty, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        const size_t x = static_cast<size_t>(slot * kTile + tx);
        const size_t y = static_cast<size_t>(ty);
        const size_t off = (y * static_cast<size_t>(kWidth) + x) * 4u;
        rgba[off + 0u] = r;
        rgba[off + 1u] = g;
        rgba[off + 2u] = b;
        rgba[off + 3u] = a;
    };

    for (int32_t ty = 0; ty < kTile; ++ty) {
        for (int32_t tx = 0; tx < kTile; ++tx) {
            const float nx = (static_cast<float>(tx) - kCenter) * kInvRadius;
            const float ny = (static_cast<float>(ty) - kCenter) * kInvRadius;
            const float r2 = nx * nx + ny * ny;
            const float r = std::sqrt(r2);
            const bool inside_margin = (tx >= 2 && tx < kTile - 2 && ty >= 2 && ty < kTile - 2);
            const float sm = smoothstep01(1.0f, 0.0f, r);

            // Slot 0: GlowOrb — hot Gaussian core + wide velvety bloom halo (firefly / sunlit pollen orb).
            {
                float a = 0.0f;
                if (inside_margin && r < 1.0f) {
                    const float core = std::exp(-8.0f * r2);
                    const float halo = std::pow(sm, 1.95f) * 0.72f;
                    a = std::clamp(core * 0.94f + halo, 0.0f, 1.0f);
                }
                write_px(0, tx, ty, 255u, 255u, 255u, to_u8_clamped(a));
            }

            // Slot 1: SparkleStar — crisp pinched 4-point diamond star glint layered over a soft circular bloom core.
            {
                float a = 0.0f;
                if (inside_margin) {
                    const float ax = std::fabs(nx);
                    const float ay = std::fabs(ny);
                    const float edge = smoothstep01(1.0f, 0.88f, std::max(ax, ay));
                    if (edge > 0.0f) {
                        const float tx_fall = std::clamp(1.0f - ax, 0.0f, 1.0f);
                        const float ty_fall = std::clamp(1.0f - ay, 0.0f, 1.0f);
                        const float w_h = 0.028f + 0.165f * tx_fall * tx_fall;
                        const float w_v = 0.028f + 0.165f * ty_fall * ty_fall;
                        const float spike_h = std::exp(-(ay * ay) / (w_h * w_h)) * std::pow(tx_fall, 1.25f);
                        const float spike_v = std::exp(-(ax * ax) / (w_v * w_v)) * std::pow(ty_fall, 1.25f);
                        const float star = std::max(spike_h, spike_v);
                        const float halo = (r < 1.0f)
                            ? (std::exp(-11.0f * r2) * 0.90f + std::pow(sm, 2.35f) * 0.36f)
                            : 0.0f;
                        a = std::clamp((std::max(star, halo) + 0.38f * star * halo) * edge, 0.0f, 1.0f);
                    }
                }
                write_px(1, tx, ty, 255u, 255u, 255u, to_u8_clamped(a));
            }

            // Slot 2: SoftPebble — antialiased organic 3-lobe rounded pebble with subtle top-left highlight.
            {
                const float ang = std::atan2(ny, nx);
                const float rad_limit = 0.77f + 0.09f * std::cos(3.0f * ang - 0.55f)
                                              + 0.06f * std::cos(2.0f * ang + 0.90f)
                                              + 0.03f * std::sin(5.0f * ang);
                const float dist = r - rad_limit;
                float a = 0.0f;
                if (inside_margin) {
                    a = smoothstep01(0.06f, -0.06f, dist);
                }
                const float lit = (-nx * 0.65f - ny * 0.76f);
                const float sx = nx + 0.28f;
                const float sy = ny + 0.30f;
                const float spec = std::exp(-5.5f * (sx * sx + sy * sy));
                const float shade = std::clamp(0.84f + 0.14f * lit + 0.14f * spec, 0.64f, 1.0f);
                const uint8_t gray = to_u8_clamped(shade);
                write_px(2, tx, ty, gray, gray, gray, to_u8_clamped(a));
            }

            // Slot 3: EmberHalo — concentrated warm spark core + snappy tight ember halo for button bursts.
            {
                float a = 0.0f;
                if (inside_margin && r < 1.0f) {
                    const float core = std::exp(-17.5f * r2);
                    const float halo = std::pow(sm, 2.9f) * 0.56f;
                    a = std::clamp(core + halo, 0.0f, 1.0f);
                }
                write_px(3, tx, ty, 255u, 255u, 255u, to_u8_clamped(a));
            }
        }
    }

    return rgba;
}

TextureHandle Renderer::ensure_particle_atlas_texture() {
    if (particle_atlas_tex_) return particle_atlas_tex_;
    if (!backend_) return TextureHandle{};

    const std::vector<uint8_t> rgba = build_particle_atlas_rgba();
    const TextureHandle tex = backend_->create_texture_rgba(
        kParticleAtlasWidth, kParticleAtlasHeight, TextureAccess::Static, rgba.data(), kParticleAtlasWidth * 4);
    if (!tex) return TextureHandle{};

    backend_->set_texture_blend_mode(tex, BlendMode::Blend);
    backend_->set_texture_scale_mode(tex, ScaleMode::Linear);
    particle_atlas_blend_ = BlendMode::Blend;
    particle_atlas_tex_ = tex;
    return tex;
}

void Renderer::draw_soft_particle(float cx, float cy, float rx, float ry,
                                  ants::assets::ColorRGBA color,
                                  ParticleSprite sprite,
                                  bool additive) {
    if (!backend_ || rx <= 0.0f || ry <= 0.0f) return;
    const uint8_t alpha = scaled_alpha(color.a);
    if (alpha == 0u) return;

    const TextureHandle tex = ensure_particle_atlas_texture();
    if (!tex) return;

    const BlendMode desired = additive ? BlendMode::Add : BlendMode::Blend;
    if (particle_atlas_blend_ != desired) {
        backend_->set_texture_blend_mode(tex, desired);
        particle_atlas_blend_ = desired;
    }
    backend_->set_texture_color_mod(tex, color.r, color.g, color.b);
    backend_->set_texture_alpha_mod(tex, alpha);

    const int32_t slot = static_cast<int32_t>(static_cast<uint8_t>(sprite) & 3u);
    // 1-px inset inside the guaranteed 2-px zero-alpha border avoids cross-tile linear bleed on any GPU.
    const SDL_Rect src{slot * kParticleAtlasTileSize + 1, 1,
                       kParticleAtlasTileSize - 2, kParticleAtlasTileSize - 2};
    const float ox = static_cast<float>(picture_.x + origin_.x);
    const float oy = static_cast<float>(picture_.y + origin_.y);
    const SDL_FRect dst{ox + cx - rx, oy + cy - ry, rx * 2.0f, ry * 2.0f};
    backend_->copy_f(tex, &src, &dst);
}

}  // namespace ants::app
