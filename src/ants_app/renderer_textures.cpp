// TextureCache (paletted CHD sprite textures) and zoomed offscreen world-target pass (begin_world_target / end_world_target).
// Split out of renderer.cpp to keep renderer.cpp focused and under 1,000 lines.

#include "ants_app/renderer.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>

namespace ants::app {

// ============================================================================
// TextureCache Implementation
// ============================================================================

// Authentic Ants HUD palette tables from Ants.exe (31 entries for indices 1..31, VA 0x100EA70)
// Team 0 (Green in remake, Team 3 in Ants.exe VA 0x10023E0)
static const ants::assets::ColorRGBA AUTHENTIC_GREEN_HUD[31] = {
    {251, 251, 255, 255}, {191, 239, 227, 255}, {115, 191, 155, 255}, { 59, 151, 111, 255},
    { 51, 143, 103, 255}, { 39, 135,  95, 255}, { 31, 127,  87, 255}, { 23, 119,  79, 255},
    { 23, 115,  79, 255}, { 43, 107,  79, 255}, { 43, 104,  95, 255}, { 43,  99,  97, 255},
    { 19,  99,  75, 255}, { 47, 107,  75, 255}, { 43,  95,  67, 255}, { 43,  87,  63, 255},
    { 23,  83,  63, 255}, { 27,  75,  63, 255}, { 19,  71,  47, 255}, { 27,  67,  43, 255},
    { 23,  59,  39, 255}, { 19,  55,  47, 255}, { 19,  43,  27, 255}, { 11,  19,   7, 255},
    {  0,   0,   0, 255}, {243, 219,  55, 255}, {211, 183,   0, 255}, {183, 155,   0, 255},
    {151, 119,   0, 255}, {119,  87,   7, 255}, { 71,  63,   7, 255}
};

// Team 1 (Red in remake, Team 2 in Ants.exe VA 0x1002360)
static const ants::assets::ColorRGBA AUTHENTIC_RED_HUD[31] = {
    {251, 251, 255, 255}, {247, 175, 239, 255}, {227, 111, 163, 255}, {211,  83, 139, 255},
    {195,  67, 115, 255}, {195,  39, 123, 255}, {171,  63, 111, 255}, {171,  35, 119, 255},
    {175,  31, 115, 255}, {163,  31, 103, 255}, {143,  35,  99, 255}, {147,  35,  83, 255},
    {139,  35,  75, 255}, {131,  35,  71, 255}, {111,  43,  75, 255}, {107,  39,  71, 255},
    {107,  35,  55, 255}, { 87,  39,  67, 255}, { 87,  31,  47, 255}, { 67,  43,  43, 255},
    { 71,  27,  39, 255}, { 63,  27,  35, 255}, { 39,  15,  23, 255}, { 19,   7,  11, 255},
    {  0,   0,   0, 255}, {243, 219,  55, 255}, { 21, 183,   0, 255}, {183, 155,   0, 255},
    {151, 119,   0, 255}, {119,  87,   7, 255}, { 71,  63,   7, 255}
};

// Team 2 (Blue in remake, Team 1 in Ants.exe VA 0x10022E0)
static const ants::assets::ColorRGBA AUTHENTIC_BLUE_HUD[31] = {
    {251, 251, 255, 255}, {179, 191, 235, 255}, {115, 121, 219, 255}, { 79, 135, 199, 255},
    { 75, 123, 183, 255}, { 79, 115, 175, 255}, { 63, 103, 179, 255}, { 75, 103, 159, 255},
    { 55,  95, 171, 255}, { 47,  99, 163, 255}, { 51,  87, 163, 255}, { 47,  91, 155, 255},
    { 43,  95, 143, 255}, { 39,  91, 139, 255}, { 47,  71, 147, 255}, { 43,  67, 123, 255},
    { 39,  55, 107, 255}, { 31,  55,  87, 255}, { 31,  39,  79, 255}, { 27,  35,  71, 255},
    { 19,  39,  59, 255}, { 23,  27,  55, 255}, { 15,  15,  35, 255}, {  7,   7,  15, 255},
    {  0,   0,   0, 255}, {243, 219,  55, 255}, { 21, 183,   0, 255}, {183, 155,   0, 255},
    {151, 119,   0, 255}, {119,  87,   7, 255}, { 71,  63,   7, 255}
};

// Team 3 (Black in remake, Team 0 in Ants.exe VA 0x1002260)
static const ants::assets::ColorRGBA AUTHENTIC_BLACK_HUD[31] = {
    {251, 251, 255, 255}, {195, 191, 199, 255}, {146, 135, 147, 255}, {119, 127, 131, 255},
    {111, 107, 115, 255}, {115,  91, 119, 255}, {103,  91, 111, 255}, { 91,  95, 107, 255},
    { 99,  87, 103, 255}, { 91,  87,  99, 255}, { 87,  87,  91, 255}, { 79,  87,  87, 255},
    { 83,  79,  87, 255}, { 83,  67,  83, 255}, { 79,  63,  83, 255}, { 67,  55,  83, 255},
    { 63,  63,  67, 255}, { 67,  51,  71, 255}, { 59,  39,  67, 255}, { 59,  31,  63, 255},
    { 51,  35,  55, 255}, { 47,  31,  51, 255}, { 31,  19,  31, 255}, { 15,   7,  15, 255},
    {  0,   0,   0, 255}, {243, 219,  55, 255}, { 21, 183,   0, 255}, {183, 155,   0, 255},
    {151, 119,   0, 255}, {119,  87,   7, 255}, { 71,  63,   7, 255}
};

void apply_authentic_hud_palette(std::array<ants::assets::ColorRGBA, 256>& pal, uint8_t team_id) {
    // Authentic HUD palette remap for indices 1..31 (Ants.exe 0x100EA70):
    const ants::assets::ColorRGBA* hud = (team_id == 0) ? AUTHENTIC_GREEN_HUD
                                       : (team_id == 1) ? AUTHENTIC_RED_HUD
                                       : (team_id == 2) ? AUTHENTIC_BLUE_HUD
                                                        : AUTHENTIC_BLACK_HUD;
    for (size_t i = 1; i <= 31; ++i) pal[i] = hud[i - 1];
}

TextureCache::TextureCache(IRenderBackend2D* backend, const ants::assets::AssetArchive& archive)
    : backend_(backend), archive_(archive) {}

TextureCache::~TextureCache() {
    clear();
}

void TextureCache::clear() {
    if (backend_ != nullptr) {
        for (auto& pair : textures_) {
            if (pair.second) backend_->destroy_texture(pair.second);
        }
    }
    textures_.clear();
}

TextureHandle TextureCache::get_sprite_texture(uint32_t sprite_id, bool mirrored, uint8_t team_id) {
    const uint32_t eff_sprite_id = sprite_id;
    if (backend_ == nullptr || eff_sprite_id >= archive_.sprite_count()) return TextureHandle{};

    const uint64_t key = (static_cast<uint64_t>(eff_sprite_id) << 9) |
                         (static_cast<uint64_t>(team_id) << 1) |
                         (mirrored ? 1u : 0u);
    auto it = textures_.find(key);
    if (it != textures_.end()) {
        return it->second;
    }

    const auto& sp = mirrored ? archive_.get_mirrored_sprite(eff_sprite_id)
                              : archive_.get_sprite(eff_sprite_id);
    if (sp.width == 0 || sp.height == 0 || sp.pixels.empty() || sp.pitch == 0) return TextureHandle{};

    const auto pal = compose_palette(archive_.get_palette(), sp.name, team_id);
    const std::vector<uint8_t> rgba = sp.to_rgba32(pal);

    const TextureHandle tex = backend_->create_texture_rgba(
        static_cast<int32_t>(sp.width),
        static_cast<int32_t>(sp.height),
        TextureAccess::Static,
        rgba.data(),
        static_cast<int32_t>(sp.width * 4u)
    );
    if (tex) {
        backend_->set_texture_blend_mode(tex, BlendMode::Blend);
        textures_[key] = tex;
    }
    return tex;
}

// ============================================================================
// Zoomed Offscreen World Pass (begin_world_target / end_world_target)
// ============================================================================

bool Renderer::ensure_texture(PassTexture& t, int32_t tw, int32_t th, bool report) {
    if (t.texture && t.w == tw && t.h == th) return true;
    destroy_texture(t);
    const TextureHandle tex = (fail_world_target_creation_ || tw <= 0 || th <= 0 || !backend_)
                                  ? TextureHandle{}
                                  : backend_->create_texture_rgba(tw, th, TextureAccess::Target);
    if (!tex) {
        if (report) note_world_target_error(fail_world_target_creation_ ? "the test refuses the texture" : (backend_ ? backend_->last_error().c_str() : "no backend"));
        return false;
    }
    backend_->set_texture_blend_mode(tex, BlendMode::None);
    t.texture = tex;
    t.w = tw;
    t.h = th;
    return true;
}

void Renderer::destroy_texture(PassTexture& t) noexcept {
    if (t.texture && backend_) backend_->destroy_texture(t.texture);
    t = PassTexture{};
}

void Renderer::note_world_target_error(const char* what) {
    if (!world_target_error_.empty()) return;                    // (one report for one failure)
    world_target_error_ = (what != nullptr && what[0] != '\0') ? what : "unknown error";
    std::cerr << "[Renderer] Cannot make the offscreen target of the zoom: " << world_target_error_ << std::endl;
}

int32_t Renderer::max_world_extent() const noexcept {
    if (!backend_) return 0;
    int32_t side = texture_side_override_;
    if (side <= 0) {
        side = std::min(backend_->max_texture_width(), backend_->max_texture_height());
    }
    return side > 0 ? std::max(0, side - kPassMargin) : 0;
}

void Renderer::retry_world_target() {
    if (!backend_ || in_world_target_ || world_target_error_.empty()) return;
    if (++world_target_retry_frames_ < kWorldTargetRetryFrames) return;
    world_target_retry_frames_ = 0;
    const LayoutRect view = layout_.view();
    const int32_t tw = std::max(2 * view.w, static_cast<int32_t>(map_width_) * TILE_SIZE);
    const int32_t th = std::max(2 * view.h, static_cast<int32_t>(map_height_) * TILE_SIZE);
    if (pass_levels_.empty()) pass_levels_.resize(1);
    if (!ensure_texture(pass_levels_[0], tw, th, false)) return;
    if (!backend_->set_render_target(pass_levels_[0].texture)) return;
    backend_->set_render_target(TextureHandle{});
    world_target_error_.clear();                                  // it works again: the zoom levels come back, and a new failure is a new report
}

bool Renderer::begin_world_target(int64_t map_w_px, int64_t map_h_px) {
    if (!backend_ || in_world_target_ || fail_world_target_) return false;
    if (!world_target_error_.empty()) return false;               // (a failure that lasts: no new attempt at every frame; retry_world_target is the way back)
    const LayoutRect view = layout_.view();
    const zoom::Pass plan = zoom::plan(static_cast<double>(camera_.x), static_cast<double>(camera_.y), camera_.zoom, view.w, view.h, map_w_px, map_h_px, zoom::kSmoothUpscale);
    if (plan.w <= 0 || plan.h <= 0) return false;                 // (nothing of the map is in the view: the zoom 1 picture of the same origin, which is that as well)
    const bool direct_zoom_out = !software_ && camera_.zoom < zoom::kNormal;
    const int needed_depth = direct_zoom_out ? 0 : plan.depth;
    for (size_t k = static_cast<size_t>(needed_depth) + 1; k < pass_levels_.size(); ++k) destroy_texture(pass_levels_[k]);
    pass_levels_.resize(static_cast<size_t>(needed_depth) + 1);
    for (int k = 0; k <= needed_depth; ++k) {
        if (!ensure_texture(pass_levels_[static_cast<size_t>(k)], plan.cap_w >> k, plan.cap_h >> k, true)) return false;
    }
    if (!direct_zoom_out && !ensure_texture(lattice_, view.w + kLatticeMargin, view.h + kLatticeMargin, true)) return false;
    if (!backend_->set_render_target(pass_levels_[0].texture)) {
        note_world_target_error(backend_->last_error().c_str());
        return false;
    }
    pass_ = TargetPass{camera_, picture_, picture_inset_, origin_};
    plan_ = plan;
    camera_.zoom = zoom::kNormal;                              // (a camera of the zoom 1 whose view is the target: the world code's numbers are texels)
    camera_.x = static_cast<float>(plan.x0);
    camera_.y = static_cast<float>(plan.y0);
    camera_.world_x = plan.x0;
    camera_.world_y = plan.y0;
    camera_.set_view(LayoutRect{0, 0, plan.w, plan.h});
    target_view_ = LayoutRect{0, 0, plan.w, plan.h};
    picture_ = target_view_;
    picture_inset_ = false;
    origin_ = LayoutPoint{};
    in_world_target_ = true;
    ++world_target_passes_;
    backend_->clear(0, 0, 0, 255);                             // (the black that the frame starts with: what the map does not cover)
    return true;
}

void Renderer::end_world_target() {
    if (!in_world_target_ || !backend_) return;
    in_world_target_ = false;
    camera_ = pass_.camera;
    picture_ = pass_.picture;
    picture_inset_ = pass_.picture_inset;
    origin_ = pass_.origin;
    const zoom::Pass& p = plan_;
    const LayoutRect view = layout_.view();
    if (!software_ && camera_.zoom < zoom::kNormal) {
        backend_->set_render_target(TextureHandle{});
        const SDL_Rect clip = placed(view.x, view.y, view.w, view.h);
        backend_->set_clip_rect(&clip);
        backend_->fill_rect(clip, Color4u8{0, 0, 0, 255}, BlendMode::None);
        const double z = p.scale / static_cast<double>(1 << p.depth);
        const SDL_Rect src{0, 0, p.w, p.h};
        const SDL_FRect dst{static_cast<float>(clip.x + p.left), static_cast<float>(clip.y + p.top), static_cast<float>(p.w * z), static_cast<float>(p.h * z)};
        backend_->set_texture_scale_mode(pass_levels_[0].texture, ScaleMode::Nearest);
        backend_->copy_f(pass_levels_[0].texture, &src, &dst);
        return;
    }
    int32_t lw = p.w;
    int32_t lh = p.h;
    for (int k = 1; k <= p.depth; ++k) {
        const TextureHandle from = pass_levels_[static_cast<size_t>(k) - 1].texture;
        const TextureHandle to = pass_levels_[static_cast<size_t>(k)].texture;
        const SDL_Rect src{0, 0, lw, lh};
        lw >>= 1;
        lh >>= 1;
        const SDL_Rect dst{0, 0, lw, lh};
        backend_->set_texture_scale_mode(from, ScaleMode::Linear);
        backend_->set_render_target(to);
        backend_->copy(from, &src, &dst);
    }
    const TextureHandle last = pass_levels_[static_cast<size_t>(p.depth)].texture;
    backend_->set_texture_scale_mode(last, p.smooth ? ScaleMode::Linear : ScaleMode::Nearest);
    const double fw = static_cast<double>(lw) * p.scale;
    const double fh = static_cast<double>(lh) * p.scale;
    const int64_t m0x = static_cast<int64_t>(std::floor(p.left));
    const int64_t m0y = static_cast<int64_t>(std::floor(p.top));
    const double fx = p.left - static_cast<double>(m0x);
    const double fy = p.top - static_cast<double>(m0y);
    const int32_t sw = static_cast<int32_t>(std::ceil(fx + fw));
    const int32_t sh = static_cast<int32_t>(std::ceil(fy + fh));
    backend_->set_render_target(lattice_.texture);
    backend_->clear(0, 0, 0, 255);
    const SDL_Rect src{0, 0, lw, lh};
    if (software_) {
        const SDL_Rect whole{0, 0, sw, sh};
        backend_->copy(last, &src, &whole);
    } else {
        const SDL_FRect exact{static_cast<float>(fx), static_cast<float>(fy), static_cast<float>(fw), static_cast<float>(fh)};
        backend_->copy_f(last, &src, &exact);
    }
    backend_->set_render_target(TextureHandle{});
    const SDL_Rect clip = placed(view.x, view.y, view.w, view.h);
    backend_->set_clip_rect(&clip);
    const int32_t vx0 = static_cast<int32_t>(std::max<int64_t>(0, m0x));
    const int32_t vy0 = static_cast<int32_t>(std::max<int64_t>(0, m0y));
    const int32_t vx1 = static_cast<int32_t>(std::min<int64_t>(view.w, m0x + sw));
    const int32_t vy1 = static_cast<int32_t>(std::min<int64_t>(view.h, m0y + sh));
    if (vx0 > 0 || vy0 > 0 || vx1 < view.w || vy1 < view.h) {
        backend_->fill_rect(clip, Color4u8{0, 0, 0, 255}, BlendMode::None);
    }
    if (vx1 > vx0 && vy1 > vy0) {
        const SDL_Rect cut{static_cast<int32_t>(vx0 - m0x), static_cast<int32_t>(vy0 - m0y), vx1 - vx0, vy1 - vy0};
        const SDL_Rect dst = placed(view.x + vx0, view.y + vy0, vx1 - vx0, vy1 - vy0);
        backend_->set_texture_scale_mode(lattice_.texture, ScaleMode::Nearest);
        backend_->copy(lattice_.texture, &cut, &dst);
    }
}

}  // namespace ants::app
