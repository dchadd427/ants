#include "ants_app/renderer.hpp"
#include "deck_projection.hpp"
#include "ants_app/render_backend_gpu.hpp"
#include "ants_app/canvas_layout.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/gpu3d_world.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <cstdio>
#include <cctype>

namespace ants::app {

namespace {

float sample_renderer3d_sim_elevation(const void* ctx, float wx_tiles, float wz_tiles) noexcept {
    const auto* r3d = static_cast<const render3d::Renderer3D*>(ctx);
    if (r3d == nullptr || !r3d->terrain().has_sim_elevation()) return 0.0f;
    return r3d->terrain().sample_sim_elevation(wx_tiles, wz_tiles);
}

}  // namespace

void apply_authentic_hud_palette(std::array<ants::assets::ColorRGBA, 256>& pal, uint8_t team_id);

std::array<ants::assets::ColorRGBA, 256> TextureCache::compose_palette(const std::array<ants::assets::ColorRGBA, 256>& base,
                                                                       const std::string& image_name,
                                                                       uint8_t team_id) {
    auto pal = base;
    if (team_id >= ANT_COLOR_BASE && team_id < ANT_COLOR_BASE + 4) {
        // Original ant blit (Ants.exe FUN_0102cfef, remap enabled by FUN_0101b802): the color offset is added to
        // every non-transparent pixel index; the callback at 0x101b7eb exempts image names starting with a digit.
        // Offsets by remake player id 0..3 (green, red, blue, black) = {60, 40, 20, 0}.
        static constexpr uint8_t kOffset[4] = { 60, 40, 20, 0 };
        const bool exempt = !image_name.empty() && std::isdigit(static_cast<unsigned char>(image_name[0])) != 0;
        const uint8_t offset = kOffset[team_id - ANT_COLOR_BASE];
        if (!exempt && offset != 0) {
            for (size_t i = 0; i < 256; ++i) {
                if (i == ants::assets::CHD_COLOR_KEY_INDEX) continue;
                pal[i] = base[(i + offset) & 0xFF];
            }
        }
        return pal;
    }
    if (team_id < 4) {
        // Legacy HUD path. Ramp indices 80..99 map to the team ramp (Green +60, Red +40, Blue +20, Black +0).
        static constexpr size_t kRampOffset[4] = { 60, 40, 20, 0 };
        const size_t offset = kRampOffset[team_id];
        if (offset > 0) {
            for (size_t i = 80; i <= 99; ++i) pal[i] = base[i + offset];
        }
        apply_authentic_hud_palette(pal, team_id);
    }
    return pal;
}

// ============================================================================
// ViewportCamera Implementation
// ============================================================================

void ViewportCamera::center_on(int32_t world_px, int32_t world_py, uint32_t map_w, uint32_t map_h) {
    if (zoom == zoom::kNormal && overscroll_px == 0) {
        x = static_cast<float>(world_px - viewport_w / 2);
        y = static_cast<float>(world_py - viewport_h / 2);
    } else {                                                   // the middle of what the view shows at this zoom
        x = static_cast<float>(static_cast<double>(world_px) - zoom::visible_exact(viewport_w, zoom) / 2.0);
        y = static_cast<float>(static_cast<double>(world_py) - zoom::visible_exact(viewport_h, zoom_y()) / 2.0);
    }
    clamp_to_bounds(map_w, map_h);
}

// The view never shows beyond the map: the origin stays in [0, map - the world that the view shows]. A map that is smaller than that on an axis has no such range (a 16 x 16 map is 512
// pixels wide, the 16:9 view is 762): the camera is fixed on that axis, at the origin that centres the map in the view when `centre_small_maps` (a negative one: the world pixel 0 is right
// of the view's left edge; what the map does not cover stays the color that the frame starts with, black) and at 0 otherwise. At the zoom 1 this is the camera's own arithmetic as it always
// was; at another zoom the origin is put on the grid of one screen pixel (view_zoom.hpp) and held by the same rule over the world that the view shows then.
void ViewportCamera::clamp_to_bounds(uint32_t map_w, uint32_t map_h) {
    const int32_t map_px_w = static_cast<int32_t>(map_w * TILE_SIZE);
    const int32_t map_px_h = static_cast<int32_t>(map_h * TILE_SIZE);
    if (overscroll_px > 0) {
        // 3D mode: unlimited continuous sub-pixel camera positioning across the map + grassy meadow apron.
        const double ov = static_cast<double>(overscroll_px);
        const double vis_w = zoom::visible_exact(viewport_w, zoom);
        const double vis_h = zoom::visible_exact(viewport_h, zoom_y());
        if (static_cast<double>(map_px_w) + 2.0 * ov > vis_w) {
            const double lo = -ov;
            const double hi = static_cast<double>(map_px_w) + ov - vis_w;
            x = static_cast<float>(std::clamp(static_cast<double>(x), lo, hi));
        } else {
            x = centre_small_maps ? static_cast<float>((static_cast<double>(map_px_w) - vis_w) * 0.5) : 0.0f;
        }
        if (static_cast<double>(map_px_h) + 2.0 * ov > vis_h) {
            // Leave room to focus the northernmost raised tile at shallow pitch.
            const double lo = -ov - (has_elevation() ? 5.5 * TILE_SIZE * std::max(0.0f, pitch().lift - render3d::kLift) : 0.0);
            const double hi = static_cast<double>(map_px_h) + ov - vis_h;
            y = static_cast<float>(std::clamp(static_cast<double>(y), lo, hi));
        } else {
            y = centre_small_maps ? static_cast<float>((static_cast<double>(map_px_h) - vis_h) * 0.5) : 0.0f;
        }
        world_x = static_cast<int32_t>(std::floor(x));
        world_y = static_cast<int32_t>(std::floor(y));
        return;
    }
    if (zoom == zoom::kNormal) {
        if (map_px_w > viewport_w) x = std::clamp(x, 0.0f, static_cast<float>(map_px_w - viewport_w));
        else x = centre_small_maps ? static_cast<float>((map_px_w - viewport_w) / 2) : 0.0f;
        if (map_px_h > viewport_h) y = std::clamp(y, 0.0f, static_cast<float>(map_px_h - viewport_h));
        else y = centre_small_maps ? static_cast<float>((map_px_h - viewport_h) / 2) : 0.0f;
        world_x = static_cast<int32_t>(x);
        world_y = static_cast<int32_t>(y);
        return;
    }
    x = static_cast<float>(zoom::clamp_origin(zoom::snap(static_cast<double>(x), zoom), zoom, viewport_w, map_px_w, centre_small_maps));
    y = static_cast<float>(zoom::clamp_origin(zoom::snap(static_cast<double>(y), zoom), zoom, viewport_h, map_px_h, centre_small_maps));
    world_x = static_cast<int32_t>(std::floor(x));
    world_y = static_cast<int32_t>(std::floor(y));
}

void ViewportCamera::set_tilt(zoom::Tilt next, uint32_t map_w, uint32_t map_h) {
    if (tilt.preset == next.preset && tilt.dynamic == next.dynamic) return;
    const auto before = pitch();
    int32_t gx = 0, gy = 0;
    pick_ground_at_offset(viewport_w / 2, viewport_h / 2, gx, gy);
    const float height = sample_elevation_tiles(static_cast<float>(deck_pixel_x(*this, gx, gy)) / TILE_SIZE,
                                                static_cast<float>(gy) / TILE_SIZE) * TILE_SIZE;
    tilt = next;
    if (overscroll_px == 0 || !map_w || !map_h) return;
    const auto after = pitch();
    y += height * (before.lift - after.lift);
    y += 0.5f * static_cast<float>(viewport_h) / zoom * (1.0f / before.scale - 1.0f / after.scale);
    clamp_to_bounds(map_w, map_h);
}

void ViewportCamera::set_zoom(float level, int32_t anchor_dx, int32_t anchor_dy, uint32_t map_w, uint32_t map_h) {
    if (!(level >= zoom::kSmallest && level <= (overscroll_px > 0 ? zoom::kIn3D : zoom::kIn))) return;          // (also a NaN)
    if (overscroll_px > 0) {
        const double ax = static_cast<double>(anchor_dx);
        const double ay = static_cast<double>(anchor_dy);
        const double raw_x = static_cast<double>(x) + ax / static_cast<double>(zoom) - ax / static_cast<double>(level);
        int32_t gx = 0, gy = 0;
        pick_ground_at_offset(anchor_dx, anchor_dy, gx, gy);
        const float anchor_height = sample_elevation_tiles(static_cast<float>(deck_pixel_x(*this, gx, gy)) / TILE_SIZE,
                                                          static_cast<float>(gy) / TILE_SIZE) * TILE_SIZE;
        const auto next = tilt.at(level);
        const double raw_y = static_cast<double>(y) + ay / zoom_y() - ay / (level * next.scale)
                           + anchor_height * (pitch().lift - next.lift);
        zoom = level;
        x = static_cast<float>(raw_x);
        y = static_cast<float>(raw_y);
        clamp_to_bounds(map_w, map_h);
        return;
    }
    zoom::Camera from;
    from.x = static_cast<double>(zoom == zoom::kNormal ? static_cast<float>(world_x) : x);        // (at the zoom 1 the origin that the input code reads is world_x)
    from.y = static_cast<double>(zoom == zoom::kNormal ? static_cast<float>(world_y) : y);
    from.zoom = zoom;
    const zoom::Camera to = zoom::zoomed(from, level, anchor_dx, anchor_dy, viewport_w, viewport_h, static_cast<int64_t>(map_w) * TILE_SIZE, static_cast<int64_t>(map_h) * TILE_SIZE, centre_small_maps);
    zoom = level;
    x = static_cast<float>(to.x);
    y = static_cast<float>(to.y);
    world_x = static_cast<int32_t>(std::floor(x));
    world_y = static_cast<int32_t>(std::floor(y));
}

bool ViewportCamera::world_to_screen(int32_t wx, int32_t wy, int32_t& sx, int32_t& sy) const noexcept {
    if (zoom == zoom::kNormal && overscroll_px == 0) {
        sx = view_x + (wx - static_cast<int32_t>(x));
        sy = view_y + (wy - static_cast<int32_t>(y));
        return (sx >= view_x - TILE_SIZE && sx <= view_x + viewport_w &&
                sy >= view_y - TILE_SIZE && sy <= view_y + viewport_h);
    }
    const double z = static_cast<double>(zoom);
    sx = view_x + static_cast<int32_t>(std::floor((static_cast<double>(wx) - static_cast<double>(x)) * z));
    sy = view_y + static_cast<int32_t>(std::floor((static_cast<double>(wy) - static_cast<double>(y)) * zoom_y()));
    const int32_t margin = static_cast<int32_t>(static_cast<double>(TILE_SIZE) * z);
    return (sx >= view_x - margin && sx <= view_x + viewport_w &&
            sy >= view_y - margin && sy <= view_y + viewport_h);
}

bool ViewportCamera::screen_to_world(int32_t sx, int32_t sy, int32_t& wx, int32_t& wy) const noexcept {
    if (sx < view_x || sx >= view_x + viewport_w ||
        sy < view_y || sy >= view_y + viewport_h) {
        return false;
    }
    if (zoom == zoom::kNormal && overscroll_px == 0) {
        wx = static_cast<int32_t>(x) + (sx - view_x);
        wy = static_cast<int32_t>(y) + (sy - view_y);
    } else {
        wx = zoom::world_at(static_cast<double>(x), zoom, sx - view_x);
        wy = zoom::world_at(static_cast<double>(y), zoom_y(), sy - view_y);
    }
    return true;
}

int32_t ViewportCamera::elevation_lift_px(int32_t wx_px, int32_t wy_px) const noexcept {
    if (elevation_sampler == nullptr) return 0;
    const float h = elevation_sampler(elevation_ctx,
                                      static_cast<float>(wx_px) / static_cast<float>(TILE_SIZE),
                                      static_cast<float>(wy_px) / static_cast<float>(TILE_SIZE));
    return static_cast<int32_t>(std::lround(static_cast<double>(h) * static_cast<double>(pitch().lift) *
                                            static_cast<double>(TILE_SIZE)));
}

void ViewportCamera::pick_ground_at_offset(int32_t off_x, int32_t off_y, int32_t& wx, int32_t& wy) const noexcept {
    wx = world_x_at(off_x);
    wy = world_y_at(off_y);
    if (elevation_sampler == nullptr) return;

    // Invert oblique projection: wz - kLift * H(wx, wz) = wz0, scanning front-to-back (+Z -> -Z)
    // so steep ridges/cliffs always pick the frontmost visible surface under the cursor (#358).
    const double inv_tile = 1.0 / static_cast<double>(TILE_SIZE);
    const double wx_tiles = (static_cast<double>(wx) + 0.5) * inv_tile;
    const double wz0 = (static_cast<double>(wy) + 0.5) * inv_tile;
    const double k = static_cast<double>(pitch().lift);
    // Intersect the horizontal deck before tracing the bed below. Return
    // logical coordinates for all existing tile, food and ant hit tests.
    const int deck_y = wy + static_cast<int>(std::lround(k * 3.912 * TILE_SIZE));
    for (const auto& p : decks) {
        const int logical_x = wx - p.offset256() / 8;
        if (p.x256 && p.contains(logical_x / TILE_SIZE, deck_y / TILE_SIZE)) {
            wx = logical_x;
            wy = deck_y;
            return;
        }
    }
    constexpr double kMaxElevTiles = 4.50;
    const int kSteps = std::max(56, static_cast<int>(std::ceil(k * 72.0)));
    const double wz_hi = wz0 + k * kMaxElevTiles;
    const double wz_lo = wz0 - 0.05;
    const double step = (wz_hi - wz_lo) / static_cast<double>(kSteps);

    auto residual = [&](double wz) noexcept -> double {
        const double h = static_cast<double>(elevation_sampler(elevation_ctx,
                                                               static_cast<float>(wx_tiles),
                                                               static_cast<float>(wz)));
        return wz - k * h - wz0;
    };

    double prev_z = wz_hi;
    double prev_f = residual(prev_z);
    double hit_z = wz0;
    bool found = false;
    for (int i = 1; i <= kSteps; ++i) {
        const double curr_z = wz_hi - step * static_cast<double>(i);
        const double curr_f = residual(curr_z);
        if (curr_f <= 0.0 && prev_f >= 0.0) {
            double lo = curr_z;
            double hi = prev_z;
            for (int b = 0; b < 12; ++b) {
                const double mid = 0.5 * (lo + hi);
                if (residual(mid) <= 0.0) lo = mid;
                else hi = mid;
            }
            hit_z = 0.5 * (lo + hi);
            found = true;
            break;
        }
        prev_z = curr_z;
        prev_f = curr_f;
    }
    if (found) {
        wy = static_cast<int32_t>(std::floor(hit_z * static_cast<double>(TILE_SIZE)));
    }
}

bool ViewportCamera::screen_to_world_ground(int32_t sx, int32_t sy, int32_t& wx, int32_t& wy) const noexcept {
    if (sx < view_x || sx >= view_x + viewport_w ||
        sy < view_y || sy >= view_y + viewport_h) {
        return false;
    }
    pick_ground_at_offset(sx - view_x, sy - view_y, wx, wy);
    return true;
}

bool ViewportCamera::world_to_screen_elevated(int32_t wx, int32_t wy, int32_t& sx, int32_t& sy) const noexcept {
    if (has_elevation()) wx = deck_pixel_x(*this, wx, wy);
    return world_to_screen(wx, wy - elevation_lift_px(wx, wy), sx, sy);
}


// ============================================================================
// Renderer Implementation
// ============================================================================

Renderer::Renderer()
    : graphics_quality_3d_(render3d::kDefaultGraphicsQuality) {}

Renderer::~Renderer() {
    shutdown();
}

void Renderer::set_hyperrealism_preview(bool enabled) noexcept {
    hyperrealism_preview_ = enabled;
    if (renderer_3d_) renderer_3d_->set_hyperrealism_preview(enabled);
}

bool Renderer::load_hyper_photo_assets(const std::string& dir) {
    if (gpu_world_3d_) return gpu_world_3d_->load_photos(dir);
    return renderer_3d_ && renderer_3d_->load_hyper_photo_assets(dir);
}

bool Renderer::hyperrealism_preview() const noexcept { return hyperrealism_preview_; }

void Renderer::set_render_scale_3d(float scale) noexcept {
    render_scale_3d_ = std::isfinite(scale) ? std::clamp(scale, 0.5f, 1.0f) : 1.0f;
}

bool Renderer::init(SDL_Window* window,
                    const ants::assets::AssetArchive& archive,
                    BackendKind backend_kind) {
    shutdown();
    sdl_window_ = window;
    archive_ = &archive;

    if (backend_kind == BackendKind::Gpu2d) {
        auto gpu = std::make_unique<SdlGpu2dBackend>();
        // ANTS_GPU_DEBUG=1 turns on the SDL_GPU debug layer (D3D12 / Vulkan validation); the driver follows SDL_HINT_GPU_DRIVER.
        const char* gpu_debug = SDL_getenv_unsafe("ANTS_GPU_DEBUG");
        if (!gpu->init(window, nullptr, gpu_debug != nullptr && gpu_debug[0] == '1')) {
            std::cerr << "[Renderer] Failed to initialize SdlGpu2dBackend: " << gpu->last_error() << std::endl;
            archive_ = nullptr;
            return false;
        }
        backend_ = std::move(gpu);
    } else if (backend_kind == BackendKind::Gl2d) {
        auto gl = std::make_unique<Gl2dBackend>();
        if (!gl->init(window)) {
            std::cerr << "[Renderer] Failed to initialize Gl2dBackend: " << gl->last_error() << std::endl;
            archive_ = nullptr;
            return false;
        }
        backend_ = std::move(gl);
    } else {
        auto sdl = std::make_unique<Sdl2dBackend>();
        if (!sdl->init(window)) {
            std::cerr << "[Renderer] Failed to create SDL Renderer: " << sdl->last_error() << std::endl;
            archive_ = nullptr;
            return false;
        }
        backend_ = std::move(sdl);
    }

    software_ = backend_->is_software();
    backend_->set_logical_size(canvas_w_, canvas_h_);      // the picture is scaled into the window: the largest scale that fits, centred, bars where the shapes differ

    texture_cache_ = std::make_unique<TextureCache>(backend_.get(), archive);

#ifdef ANTS_ENABLE_SDL_TTF
    if (TTF_Init()) {
        ttf_initialized_ = true;
        // The bundled UI face is Libre Franklin Medium (SIL Open Font License, assets/fonts/LibreFranklin-OFL.txt).
        // System fonts serve as a fallback only if the bundled asset is absent.
        const std::vector<std::string> font_candidates = {
            data_root_ + "assets/fonts/LibreFranklin-Medium.ttf",
            "C:\\Windows\\Fonts\\framd.ttf",
            "C:\\Windows\\Fonts\\arial.ttf",
            "C:\\Windows\\Fonts\\Arial.ttf",
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "/Library/Fonts/Arial.ttf",
            "/System/Library/Fonts/Supplemental/Trebuchet MS.ttf",
            "/System/Library/Fonts/Geneva.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/freefont/FreeSans.ttf"
        };
        for (const auto& path : font_candidates) {
            FILE* f = std::fopen(path.c_str(), "rb");
            if (f) {
                std::fclose(f);
                // How tall is the font's cell (ascent + descent) in em? The original's labels are sized by that cell height (GDI lfHeight), so every
                // FontSize is opened at the point size whose cell height, after the 2x supersampling, is the label's height.
                TTF_Font* probe = TTF_OpenFont(path.c_str(), 200.0f);
                if (probe == nullptr) continue;
                const double cell_ratio = static_cast<double>(TTF_GetFontAscent(probe) - TTF_GetFontDescent(probe)) / 200.0;
                TTF_CloseFont(probe);
                bool ok = cell_ratio > 0.5;
                static constexpr FontSize kSizes[kFontSizes] = {FontSize::Px12, FontSize::Px14, FontSize::Px18, FontSize::Px20, FontSize::Px24, FontSize::Px35, FontSize::Px96, FontSize::Px27, FontSize::Px10};
                for (size_t i = 0; ok && i < kFontSizes; ++i) {
                    fonts_[i] = TTF_OpenFont(path.c_str(), static_cast<float>(ttf_point_size(font_cell_height(kSizes[i]), cell_ratio)));
                    ok = fonts_[i] != nullptr;
                }
                if (ok) {
                    ttf_path_ = path;
                    std::cout << "[Renderer] High-quality TrueType font loaded: " << path << std::endl;
                    break;
                }
                for (auto& font : fonts_) {
                    if (font) TTF_CloseFont(font);
                    font = nullptr;
                }
            }
        }
        // The numbers (hit points, damage and heal, scores) use the heavy face: Libre Franklin Black, bundled beside the Medium (same family and license), a thick outline round it. Without that file they use
        // the face that draw_text uses (the Medium on a normal install), with the same outline; with no face at all the classic digits are drawn.
        number_path_ = choose_number_face(ttf_path_, data_root_ + "assets/fonts/LibreFranklin-Black.ttf");
        if (number_path_ != ttf_path_) std::cout << "[Renderer] Numbers font: " << number_path_ << std::endl;
    }
#endif

    return true;
}

void Renderer::shutdown() {
#ifdef ANTS_ENABLE_SDL_TTF
    if (backend_) {
        for (auto& pair : text_cache_) {
            if (pair.second.texture) backend_->destroy_texture(pair.second.texture);
        }
    }
    text_cache_.clear();
    drop_dialog_fonts();
    clear_number_pictures();
    for (auto& font : fonts_) {
        if (font) TTF_CloseFont(font);
        font = nullptr;
    }
    if (ttf_initialized_) {
        TTF_Quit();
        ttf_initialized_ = false;
    }
#endif

    if (rgba_texture_ && backend_) {
        backend_->destroy_texture(rgba_texture_);
    }
    rgba_texture_ = TextureHandle{};
    rgba_texture_w_ = 0;
    rgba_texture_h_ = 0;
    rgba_texture_rev_ = 0u;
    if (backend_) {
        for (auto& pair : blend_textures_) backend_->destroy_texture(pair.second);
        for (auto& pair : scaled_rgba_slots_) {
            if (pair.second.texture) backend_->destroy_texture(pair.second.texture);
        }
    }
    blend_textures_.clear();
    scaled_rgba_slots_.clear();
    for (TextureHandle& tex : gradient_textures_) {
        if (tex && backend_) backend_->destroy_texture(tex);
        tex = TextureHandle{};
    }
    if (particle_atlas_tex_ && backend_) {
        backend_->destroy_texture(particle_atlas_tex_);
    }
    particle_atlas_tex_ = TextureHandle{};
    particle_atlas_blend_ = BlendMode::Blend;
    if (arrow_tex_ && backend_) {
        backend_->destroy_texture(arrow_tex_);
    }
    arrow_tex_ = TextureHandle{};
    arrow_tex_size_ = 0;
    arrow_angle_q_ = 0;
    arrow_fill_rgba_ = 0;
    arrow_outline_rgba_ = 0;
    sdl_window_ = nullptr;
    drop_cursors_3d();
    drop_art_textures();
    for (PassTexture& t : pass_levels_) destroy_texture(t);
    pass_levels_.clear();
    destroy_texture(lattice_);
    for (auto& glyph : fixed_glyphs_) {
        if (glyph && backend_) backend_->destroy_texture(glyph);
        glyph = TextureHandle{};
    }
    if (backend_) {
        for (ChangePicture& pic : change_pictures_) {
            if (pic.texture) backend_->destroy_texture(pic.texture);
        }
    }
    change_pictures_.clear();
    clear_number_pictures();
    if (texture_cache_) {
        texture_cache_->clear();
        texture_cache_.reset();
    }
    if (renderer_3d_) {
        renderer_3d_->shutdown();
        renderer_3d_.reset();
    }
    if (gpu_world_3d_) {
        gpu_world_3d_->shutdown();   // releases every 3D resource before the backend destroys the shared device
        gpu_world_3d_.reset();
    }
    view_3d_active_ = false;
    camera_.overscroll_px = 0;
    camera_.elevation_sampler = nullptr;
    camera_.elevation_ctx = nullptr;
    backend_.reset();
    archive_ = nullptr;
}

bool Renderer::enable_view_3d(const std::string& override_models_dir, std::string* error_out) {
    if (backend_ && backend_->kind() == BackendKind::Gpu2d) {
        // Epic #339 Stage 2C: the live 3D world on the SDL_GPU RHI, sharing SdlGpu2dBackend's device and swapchain.
        if (!gpu_world_3d_) gpu_world_3d_ = std::make_unique<render3d::gpu::Gpu3DWorldRenderer>();
        if (!gpu_world_3d_->initialized() &&
            !gpu_world_3d_->init(backend_->gpu_device(), SdlGpu2dBackend::canvas_format(), data_root_, override_models_dir,
                                 error_out)) {
            gpu_world_3d_.reset();
            view_3d_active_ = false;
            camera_.overscroll_px = 0;
            return false;
        }
        gpu_world_3d_->set_team_colors(custom_team_colors_);
        gpu_world_3d_->on_level_changed();
        view_3d_active_ = true;
        ensure_cursors_3d_loaded();
        camera_.centre_small_maps = true;
        camera_.overscroll_px = 6 * TILE_SIZE;
        if (map_width_ > 0 && map_height_ > 0) camera_.clamp_to_bounds(map_width_, map_height_);
        return true;
    }
    if (!backend_ || backend_->kind() != BackendKind::Gl2d) {
        if (error_out != nullptr) *error_out = "3D view requires the OpenGL or SDL_GPU 2D backend";
        return false;
    }
    if (!renderer_3d_) {
        renderer_3d_ = std::make_unique<render3d::Renderer3D>();
        renderer_3d_->set_hyperrealism_preview(hyperrealism_preview_);
    }
    if (!renderer_3d_->initialized()) {
        if (!renderer_3d_->init(data_root_, override_models_dir, error_out)) {
            renderer_3d_.reset();
            view_3d_active_ = false;
            camera_.overscroll_px = 0;
            return false;
        }
    }
    renderer_3d_->set_team_colors(custom_team_colors_);
    renderer_3d_->set_web_resolution_cap(web_target_w_3d_, web_target_h_3d_);
    view_3d_active_ = true;
    ensure_cursors_3d_loaded();
    camera_.centre_small_maps = true;
    camera_.overscroll_px = 6 * TILE_SIZE;
    if (map_width_ > 0 && map_height_ > 0) camera_.clamp_to_bounds(map_width_, map_height_);
    renderer_3d_->on_level_changed();
    if (scene_cache_.valid) {
        renderer_3d_->preload_level(scene_cache_, archive_);
    }
    return true;
}

void Renderer::disable_view_3d() noexcept {
    view_3d_active_ = false;
    restore_default_cursor();
    camera_.centre_small_maps = !layout_.is_classic();
    camera_.overscroll_px = 0;
    camera_.elevation_sampler = nullptr;
    camera_.elevation_ctx = nullptr;
    if (map_width_ > 0 && map_height_ > 0) camera_.clamp_to_bounds(map_width_, map_height_);
}

void Renderer::set_web_resolution_cap_3d(int32_t target_w, int32_t target_h) noexcept {
    web_target_w_3d_ = (target_w > 0 && target_h > 0) ? target_w : 0;
    web_target_h_3d_ = (target_w > 0 && target_h > 0) ? target_h : 0;
    if (renderer_3d_) renderer_3d_->set_web_resolution_cap(web_target_w_3d_, web_target_h_3d_);
}

void Renderer::set_custom_team_colors(const CustomTeamColors& overrides) {
    custom_team_colors_ = overrides;
    if (renderer_3d_) {
        renderer_3d_->set_team_colors(overrides);
    }
    if (gpu_world_3d_) gpu_world_3d_->set_team_colors(overrides);
}

bool Renderer::parse_lighting_preset(const std::string& name, render3d::LightingPreset& out) noexcept {
    const auto iequals = [&](const char* target) noexcept {
        size_t i = 0;
        for (; i < name.size() && target[i] != '\0'; ++i) {
            if (std::tolower(static_cast<unsigned char>(name[i])) != static_cast<unsigned char>(target[i])) {
                return false;
            }
        }
        return i == name.size() && target[i] == '\0';
    };
    if (iequals("day")) {
        out = render3d::LightingPreset::Day;
        return true;
    }
    if (iequals("sunset")) {
        out = render3d::LightingPreset::Sunset;
        return true;
    }
    if (iequals("night")) {
        out = render3d::LightingPreset::Night;
        return true;
    }
    if (iequals("twilight")) {
        out = render3d::LightingPreset::Twilight;
        return true;
    }
    if (iequals("overcast")) {
        out = render3d::LightingPreset::Overcast;
        return true;
    }
    if (iequals("storm")) {
        out = render3d::LightingPreset::Storm;
        return true;
    }
    if (iequals("snow") || iequals("winter") || iequals("snowstorm") || iequals("snow_storm")) {
        out = render3d::LightingPreset::Snow;
        return true;
    }
    return false;
}

const char* Renderer::lighting_preset_id(render3d::LightingPreset preset) noexcept {
    switch (preset) {
        case render3d::LightingPreset::Day:      return "day";
        case render3d::LightingPreset::Sunset:   return "sunset";
        case render3d::LightingPreset::Night:    return "night";
        case render3d::LightingPreset::Twilight: return "twilight";
        case render3d::LightingPreset::Overcast: return "overcast";
        case render3d::LightingPreset::Storm:    return "storm";
        case render3d::LightingPreset::Snow:     return "snow";
    }
    return "day";
}

const char* Renderer::lighting_preset_label(render3d::LightingPreset preset) noexcept {
    switch (preset) {
        case render3d::LightingPreset::Day:      return "Daylight";
        case render3d::LightingPreset::Sunset:   return "Golden Sunset";
        case render3d::LightingPreset::Night:    return "Moonlit Night";
        case render3d::LightingPreset::Twilight: return "Dusk & Twilight";
        case render3d::LightingPreset::Overcast: return "Overcast Morning";
        case render3d::LightingPreset::Storm:    return "Rain Storm";
        case render3d::LightingPreset::Snow:     return "Snow Storm";
    }
    return "Daylight";
}

bool Renderer::set_lighting_preset_3d(const std::string& name) noexcept {
    render3d::LightingPreset parsed = render3d::LightingPreset::Day;
    if (!parse_lighting_preset(name, parsed)) return false;
    lighting_preset_3d_ = parsed;
    return true;
}

bool Renderer::render_3d_podium_stage(const render3d::PodiumStageParams& params) {
    if (!backend_ || !view_3d_active_ || !renderer_3d_ || !renderer_3d_->initialized() ||
        in_world_target_ || backend_->get_render_target()) {
        return false;
    }
    backend_->flush_batch();
    render3d::PodiumStageParams filled = params;
    filled.canvas_w = canvas_w_;
    filled.canvas_h = canvas_h_;
    backend_->get_output_size(filled.output_w, filled.output_h);
    filled.picture = picture_;
    if (filled.viewport_rect.w <= 0 || filled.viewport_rect.h <= 0) {
        filled.viewport_rect = LayoutRect{0, 0, picture_.w, picture_.h};
    }
    renderer_3d_->render_podium_stage(filled);
    restore_clip();
    return true;
}

bool Renderer::render_3d_ant_portraits(const std::vector<render3d::AntPortraitRequest>& requests) {
    if (requests.empty() || !backend_ || !view_3d_active_ || !renderer_3d_ || !renderer_3d_->initialized() ||
        in_world_target_ || backend_->get_render_target()) {
        return false;
    }
    backend_->flush_batch();
    int32_t out_w = 0;
    int32_t out_h = 0;
    backend_->get_output_size(out_w, out_h);
    renderer_3d_->render_ant_portraits(requests, canvas_w_, canvas_h_, out_w, out_h, picture_);
    restore_clip();
    return true;
}

void Renderer::draw_hud_lunchbox_icon(const LayoutRect& well, float time_sec) {
    if (well.w <= 2 || well.h <= 2 || alpha_scale_ < 32 || !backend_ || !view_3d_active_ ||
        !renderer_3d_ || !renderer_3d_->initialized() || in_world_target_ || backend_->get_render_target()) {
        return;
    }
    backend_->flush_batch();
    int32_t out_w = 0;
    int32_t out_h = 0;
    backend_->get_output_size(out_w, out_h);
    const LayoutRect shifted{well.x + origin_.x, well.y + origin_.y, well.w, well.h};
    renderer_3d_->render_hud_lunchbox_icon(shifted, time_sec, canvas_w_, canvas_h_, out_w, out_h, picture_);
    restore_clip();
}

void Renderer::draw_hud_powerup_icon(const LayoutRect& well, uint8_t powerup_type, float time_sec) {
    if (well.w <= 2 || well.h <= 2 || powerup_type < 1u || powerup_type > 5u || alpha_scale_ < 32 ||
        !backend_ || !view_3d_active_ || !renderer_3d_ || !renderer_3d_->initialized() ||
        in_world_target_ || backend_->get_render_target()) {
        return;
    }
    backend_->flush_batch();
    int32_t out_w = 0;
    int32_t out_h = 0;
    backend_->get_output_size(out_w, out_h);
    const LayoutRect shifted{well.x + origin_.x, well.y + origin_.y, well.w, well.h};
    renderer_3d_->render_hud_powerup_icon(shifted, powerup_type, time_sec, canvas_w_, canvas_h_, out_w, out_h, picture_);
    restore_clip();
}

void Renderer::set_canvas_size(int32_t w, int32_t h) {
    canvas_w_ = std::max(w, 1);
    canvas_h_ = std::max(h, 1);
    picture_ = LayoutRect{0, 0, canvas_w_, canvas_h_};         // the picture is the whole canvas until it is told otherwise
    picture_inset_ = false;
    refit_canvas();
    restore_clip();
}

void Renderer::set_picture(const LayoutRect& picture) {
    picture_ = picture;
    picture_inset_ = picture_ != LayoutRect{0, 0, canvas_w_, canvas_h_};
    restore_clip();
}

// What "no clip" means: the whole canvas when the picture is the canvas, the picture's rectangle when it sits inside a bigger canvas (the bars around it stay as they are)
void Renderer::restore_clip() {
    if (!backend_) return;
    if (picture_inset_) {
        const SDL_Rect clip = {picture_.x, picture_.y, picture_.w, picture_.h};
        backend_->set_clip_rect(&clip);
    } else {
        backend_->set_clip_rect(nullptr);
    }
}

void Renderer::refit_canvas() {
    if (!backend_) return;
    backend_->set_logical_size(canvas_w_, canvas_h_);
}

void Renderer::set_layout(const ScreenLayout& layout) {
    layout_ = layout;
    camera_.set_view(layout_.view());
    camera_.centre_small_maps = !layout_.is_classic() || view_3d_active_;                                // (wide/3D views centre maps smaller than the viewport)
    camera_.overscroll_px = view_3d_active_ ? (6 * TILE_SIZE) : 0;
    if (map_width_ > 0 && map_height_ > 0) camera_.clamp_to_bounds(map_width_, map_height_);       // a bigger view may not show more than the map has
}

void Renderer::set_level(const ants::assets::LevelData& level) {
    map_width_ = level.width;
    map_height_ = level.height;
    camera_.clamp_to_bounds(map_width_, map_height_);

    // Per-animation caches (template clocks and culling bounds)
    const size_t anim_count = archive_ ? archive_->animation_count() : 0u;
    anim_bounds_.assign(anim_count, AnimBounds{});
    anim_frame_stamp_.assign(anim_count, 0xFFFFFFFFu);
    anim_frame_cache_.assign(anim_count, 0u);

    scene_cache_ = SceneLevelCache::build(level, archive_);
    anim_id_plus_ = scene_cache_.anim_id_plus;
    anim_id_minus_ = scene_cache_.anim_id_minus;
    for (int d = 0; d < 10; ++d) {
        anim_id_digit_[d] = scene_cache_.anim_id_digit[static_cast<size_t>(d)];
    }

    map_epoch_ms_ = ants::app::sdl::ticks_ms();
    template_now_ms_ = 0;
    if (renderer_3d_ && !in_world_image_ && (!backend_ || !backend_->get_render_target())) {
        renderer_3d_->on_level_changed();
        if (view_3d_active_ && renderer_3d_->initialized()) {
            renderer_3d_->preload_level(scene_cache_, archive_);
        }
    }
    if (gpu_world_3d_) gpu_world_3d_->on_level_changed();
}

void Renderer::begin_frame() {
    if (!backend_) return;
    ++frame_counter_;
    template_now_ms_ = (anim_clock_pin_ms_ >= 0) ? static_cast<uint32_t>(anim_clock_pin_ms_)
                                                 : ants::app::sdl::ticks_ms() - map_epoch_ms_;
    backend_->clear(0, 0, 0, 255);                   // Black letterbox / background
    origin_ = LayoutPoint{};                         // (a frame starts in the picture's own numbers, whatever window the last one left open)
    restore_clip();                                  // (the picture, when it is smaller than the canvas: nothing is drawn beyond it)
}

// The part of the map view that the map covers. A map that is smaller than the view on an axis is centred in it with black around (the camera's origin is negative there): what hangs
// over the map's edge (an ant, an effect, a tall sprite of an object at the edge) is cut at the edge and does not draw onto the black. For every map that is at least as big as the view
// (all of the original's, in its own picture) this is the view itself. At a zoom the map's rectangle on the screen is the map scaled by it (inside the world pass the camera has the zoom 1
// and the view is the target: the rectangle is in texels).
LayoutRect Renderer::map_view_rect(uint32_t map_w, uint32_t map_h) const {
    const LayoutRect view = world_view();
    if (map_w == 0 || map_h == 0) return view;
    int32_t left = 0;
    int32_t top = 0;
    int32_t map_screen_w = 0;
    int32_t map_screen_h = 0;
    if (camera_.zoom == zoom::kNormal && camera_.overscroll_px == 0) {
        left = view.x - static_cast<int32_t>(camera_.x);                          // where the world pixel (0, 0) is on the screen (ViewportCamera::world_to_screen)
        top = view.y - static_cast<int32_t>(camera_.y);
        map_screen_w = static_cast<int32_t>(map_w) * TILE_SIZE;
        map_screen_h = static_cast<int32_t>(map_h) * TILE_SIZE;
    } else {
        const double z = static_cast<double>(camera_.zoom);
        left = view.x + static_cast<int32_t>(std::floor(-static_cast<double>(camera_.x) * z));
        top = view.y + static_cast<int32_t>(std::floor(-static_cast<double>(camera_.y) * camera_.zoom_y()));
        map_screen_w = static_cast<int32_t>(std::lround(static_cast<double>(map_w) * TILE_SIZE * z));
        map_screen_h = static_cast<int32_t>(std::lround(static_cast<double>(map_h) * TILE_SIZE * camera_.zoom_y()));
    }
    const int32_t x0 = std::max(view.x, left);
    const int32_t y0 = std::max(view.y, top);
    const int32_t x1 = std::min(view.right(), left + map_screen_w);
    const int32_t y1 = std::min(view.bottom(), top + map_screen_h);
    return LayoutRect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

void Renderer::render_world(const ants::sim::WorldState& world,
                            const ants::sim::Grid& grid,
                            int32_t selected_unit_id,
                            const std::vector<uint32_t>& selected_unit_ids,
                            bool /*show_all_health_bars: the original has no in-world health bar*/,
                            bool show_tile_grid,
                            int32_t mouse_x,
                            int32_t mouse_y,
                            int32_t selected_base_team_id,
                            float sub_tick_time) {
    if (!backend_) return;
    sub_tick_ms_ = static_cast<uint32_t>(std::clamp(sub_tick_time, 0.0f, 0.0499f) * 1000.0f);
    deferred_digits_.clear();
    deferred_scores_.clear();

    // Live 3D World Pass (active when --view 3d is enabled on Gl2dBackend, or on SdlGpu2dBackend through the Stage 2C
    // SDL_GPU bridge; offscreen world images stay on 2D)
    const bool gl_world_3d = view_3d_active_ && renderer_3d_ && renderer_3d_->initialized();
    if ((gl_world_3d || gpu_world_3d_ready()) && !in_world_target_ && !backend_->get_render_target()) {
        backend_->flush_batch();

        // Build pure-C++ fog-gated SceneList once (single source of truth for 3D entities & 2D overlays).
        const bool flyover = flyover_camera_.active;
        SceneInputs inputs{};
        inputs.cull_margin_tiles = kScene3DCullMarginTiles;
        if (flyover) {
            if (grid.width() <= 128u && grid.height() <= 128u) {
                inputs.cull_enabled = false;
            } else {
                const float mid_x = 0.5f * (flyover_camera_.eye[0] + flyover_camera_.target[0]);
                const float mid_z = 0.5f * (flyover_camera_.eye[2] + flyover_camera_.target[2]);
                inputs.cam_x = static_cast<int32_t>(std::floor((mid_x - 36.0f) * static_cast<float>(TILE_SIZE)));
                inputs.cam_y = static_cast<int32_t>(std::floor((mid_z - 36.0f) * static_cast<float>(TILE_SIZE)));
                inputs.view_w = 72 * TILE_SIZE;
                inputs.view_h = 72 * TILE_SIZE;
                inputs.cull_enabled = true;
            }
        } else {
            inputs.cam_x = (camera_.zoom == zoom::kNormal) ? camera_.world_x : static_cast<int32_t>(std::floor(camera_.x));
            inputs.cam_y = (camera_.zoom == zoom::kNormal) ? camera_.world_y : static_cast<int32_t>(std::floor(camera_.y));
            inputs.view_w = camera_.visible_w();
            // A cliff-top ant can project many tiles north of its logical row.
            const float extra = std::max(0.0f, camera_.pitch().lift - render3d::kLift);
            inputs.view_h = camera_.visible_h() + static_cast<int32_t>(std::ceil(6.0f * TILE_SIZE * extra));
            inputs.cull_enabled = true;
        }
        inputs.viewer_team_id = hud_team_id_;
        inputs.sub_tick_ms = sub_tick_ms_;
        inputs.template_now_ms = template_now_ms_;
        inputs.overlay_now_ms = overlay_now_ms();
        inputs.selected_unit_id = selected_unit_id;
        inputs.selected_unit_ids = &selected_unit_ids;
        inputs.selected_base_team_id = selected_base_team_id;
        inputs.health_setting = health_;
        inputs.transient_effects = &transient_effects_;
        inputs.archive = archive_;
        inputs.selection_clocks = &selection_clocks_;
        inputs.include_terrain = false;
        inputs.include_fog = false;
        scene_list::build(world, grid, scene_cache_, inputs, scene_list_);

        // Raised terrain may fill the viewport even when the zero-height map
        // projects entirely below it. Both backends need the full 3D pass.
        const LayoutRect covered = flyover
            ? LayoutRect{0, 0, picture_.w, picture_.h}
            : LayoutRect{camera_.view_x, camera_.view_y, camera_.viewport_w, camera_.viewport_h};
        if (!gl_world_3d) {
            render_world_gpu3d(world, grid, covered);
        } else {
            render3d::Render3DViewParams vp{};
            vp.canvas_w = canvas_w_;
            vp.canvas_h = canvas_h_;
            backend_->get_output_size(vp.output_w, vp.output_h);
            vp.picture = picture_;
            vp.covered = covered;
            vp.view_x = flyover ? 0 : camera_.view_x;
            vp.view_y = flyover ? 0 : camera_.view_y;
            vp.viewport_w = flyover ? picture_.w : camera_.viewport_w;
            vp.viewport_h = flyover ? picture_.h : camera_.viewport_h;
            vp.cam_x_px = camera_.x;
            vp.cam_y_px = camera_.y;
            vp.tilt = camera_.tilt;
            vp.zoom = camera_.zoom;
            vp.hud_team_id = hud_team_id_;
            vp.time_sec = static_cast<float>(template_now_ms_) * 0.001f;
            vp.show_tile_grid = show_tile_grid;
            vp.lighting_preset = lighting_preset_3d_;
            vp.graphics_quality = graphics_quality_3d_;
            vp.render_scale = render_scale_3d_;
            vp.shadows_enabled = shadows_enabled_3d_;
            vp.storm_seed = storm_seed_3d_;
            vp.show_gpu_timings = show_gpu_timings_3d_;
            vp.defer_gpu_timer_end = !flyover && defer_gpu_timer_end_3d_;
            vp.flyover = flyover_camera_;
            vp.tutorial_beacons = flyover ? nullptr : tutorial_beacons_;

            renderer_3d_->render_world(world, grid, archive_, scene_cache_, scene_list_, vp);
            camera_.decks = grid.canyon() ? grid.platforms() : decltype(camera_.decks){};
            if (renderer_3d_->terrain().has_sim_elevation()) {
                camera_.elevation_sampler = &sample_renderer3d_sim_elevation;
                camera_.elevation_ctx = renderer_3d_.get();
            } else {
                camera_.elevation_sampler = nullptr;
                camera_.elevation_ctx = nullptr;
            }
        }

        if (flyover) {
            restore_clip();
            return;
        }

        // Update damage/heal tracker and Ctrl+L digits strictly from fog-visible SceneList ants
        if (changes_ != nullptr && changes_->count() > 0) {
            for (const auto& ant : world.ants) {
                if (!health::ant_drawn(world, hud_team_id_, ant)) {
                    changes_->note_hidden(ant.id);
                }
            }
            for (const auto& vis_ant : scene_list_.ants) {
                changes_->note_position(vis_ant.id, vis_ant.draw_x, vis_ant.draw_y);
            }
        }
        if (health_.style == health::Style::Number) {
            for (const auto& sa : scene_list_.ants) {
                if (health::shown_number(health_.when, sa.hp, sa.max_hp, sa.frozen)) {
                    deferred_digits_.push_back(DeferredDigits{std::to_string(sa.hp), sa.draw_x, sa.draw_y});
                }
            }
        }

        // Composite 2D overlays (skipping effects/burns/xmarks handled natively by VfxRenderer3D)
        const SDL_Rect clip_rect = placed(covered.x, covered.y, covered.w, covered.h);
        backend_->set_clip_rect(&clip_rect);
        draw_scene_effects(scene_list_, true /* skip_3d_vfx */);
        draw_overlays(scene_list_, true /* skip_3d_vfx */);
        draw_health_marks();
        if (show_tile_grid) {
            render_tile_grid(grid, mouse_x, mouse_y);
        }
        restore_clip();
        return;
    }

    // At a zoom the world is drawn into the offscreen target (begin_world_target); at the zoom 1 straight into the view, exactly as it always was. A renderer that cannot make the target
    // (none that SDL has: every one supports targets) draws the zoom 1 picture of the same origin instead of a broken one.
    const float zoom_kept = camera_.zoom;
    const bool target = (zoomed() || force_world_target_) && begin_world_target(static_cast<int64_t>(grid.width()) * TILE_SIZE, static_cast<int64_t>(grid.height()) * TILE_SIZE);
    if (!target && zoomed()) camera_.zoom = zoom::kNormal;

    // Build pure-C++ fog-gated SceneList for this frame's active world view.
    const LayoutRect view = world_view();
    SceneInputs inputs{};
    inputs.cam_x = static_cast<int32_t>(camera_.x);
    inputs.cam_y = static_cast<int32_t>(camera_.y);
    inputs.view_w = view.w;
    inputs.view_h = view.h;
    inputs.cull_enabled = true;
    inputs.viewer_team_id = hud_team_id_;
    inputs.sub_tick_ms = sub_tick_ms_;
    inputs.template_now_ms = template_now_ms_;
    inputs.overlay_now_ms = overlay_now_ms();
    inputs.selected_unit_id = selected_unit_id;
    inputs.selected_unit_ids = &selected_unit_ids;
    inputs.selected_base_team_id = selected_base_team_id;
    inputs.health_setting = health_;
    inputs.transient_effects = &transient_effects_;
    inputs.archive = archive_;
    inputs.selection_clocks = &selection_clocks_;
    scene_list::build(world, grid, scene_cache_, inputs, scene_list_);

    if (changes_ != nullptr && changes_->count() > 0) {
        for (const auto& a : world.ants) {
            if (!health::ant_drawn(world, hud_team_id_, a)) changes_->note_hidden(a.id);
        }
        for (const auto& sa : scene_list_.ants) {
            changes_->note_position(sa.id, sa.draw_x, sa.draw_y);
        }
    }

    // 1. Clip exclusively to the part of the playfield that the map covers (the whole view, unless the map is smaller than it)
    const LayoutRect covered = map_view_rect(grid.width(), grid.height());
    const SDL_Rect clip_rect = placed(covered.x, covered.y, covered.w, covered.h);
    backend_->set_clip_rect(&clip_rect);

    // 2. Layer 1 Terrain
    render_terrain_layer1(scene_list_);

    // 3. Layer 2 Structures / Interactive Objects
    render_terrain_layer2_structures(scene_list_);

    // 4. Y-sorted sprite list (plants, ants, visual effects, flower droppers)
    draw_sorted_entities(scene_list_);

    // 4.8 Authentic Fog of War autotiling overlay
    if (scene_list_.fog_enabled) {
        render_fog_of_war(scene_list_);
    }

    // 4.9 View-container children in creation order (burn overlays, selection markers, hill brackets, transients, score bubbles)
    draw_overlays(scene_list_);
    if (!target) draw_health_marks();                 // (a zoom 1 pass: over everything of the world; at a zoom they come after the copy)

    // 5. Tile Grid Overlay (if enabled): on the screen, after the copy of a zoomed world
    if (show_tile_grid && !target) {
        render_tile_grid(grid, mouse_x, mouse_y);
    }

    // 6. Unset clipping for full-picture chrome
    restore_clip();

    if (target) {
        end_world_target();                       // the copy into the view (clipped to it)
        draw_health_marks();
        if (show_tile_grid) render_tile_grid(grid, mouse_x, mouse_y);
        restore_clip();
    }
    camera_.zoom = zoom_kept;
}

// ============================================================================
// Template animation helpers (terrain, layer-2 objects, object-list sprites)
// ============================================================================

void Renderer::draw_frame_parts(const ants::assets::AnimationSubItem& sub, int32_t sx, int32_t sy, bool mirrored,
                                uint8_t color) {
    if (!archive_ || !texture_cache_ || !backend_) return;
    // A mirrored part is written one pixel to the right of its own origin (Ants.exe part blitter 0x102cfef, mirrored
    // inner loop at 0x102d12c: the row starts at dest + width and runs backwards), which makes the reflection exact
    // about the anchor column: dx' = -dx - width, columns dx'+1 .. dx'+width.
    const int32_t mirror_shift = mirrored ? 1 : 0;
    // Original order (see frame_part_draw_order): the last stored part is drawn first, the first stored part on top.
    for (size_t k = sub.frames.size(); k-- > 0;) {
        const auto& f = sub.frames[k];
        const uint32_t sp_idx = f.sprite_index;
        const TextureHandle tex = texture_cache_->get_sprite_texture(sp_idx, mirrored, color);
        if (!tex) continue;
        const auto& sp = mirrored ? archive_->get_mirrored_sprite(sp_idx) : archive_->get_sprite(sp_idx);
        const SDL_Rect dst = placed(sx + f.dx + mirror_shift, sy + f.dy, static_cast<int>(sp.width), static_cast<int>(sp.height));
        backend_->copy(tex, nullptr, &dst);
    }
}

size_t Renderer::template_frame_index(int32_t anim_id) {
    if (!archive_ || anim_id < 0 || static_cast<size_t>(anim_id) >= anim_frame_cache_.size()) return 0;
    const size_t i = static_cast<size_t>(anim_id);
    if (anim_frame_stamp_[i] != frame_counter_) {
        const auto& seq = archive_->get_animation(static_cast<uint32_t>(anim_id));
        anim_frame_cache_[i] = static_cast<uint16_t>(seq.subitems.size() > 1 ? get_anim_subitem_by_time(seq, template_now_ms_) : 0);
        anim_frame_stamp_[i] = frame_counter_;
    }
    return anim_frame_cache_[i];
}

void Renderer::draw_template_screen(int32_t anim_id, int32_t sx, int32_t sy, uint8_t color) {
    if (!archive_ || anim_id < 0 || static_cast<size_t>(anim_id) >= archive_->animation_count()) return;
    const auto& seq = archive_->get_animation(static_cast<uint32_t>(anim_id));
    if (seq.subitems.empty()) return;
    const size_t fi = std::min(template_frame_index(anim_id), seq.subitems.size() - 1);
    draw_frame_parts(seq.subitems[fi], sx, sy, false, color);
}

const AnimBounds& Renderer::anim_bounds(int32_t anim_id) {
    static const AnimBounds kNone{};
    if (!archive_ || anim_id < 0 || static_cast<size_t>(anim_id) >= anim_bounds_.size()) return kNone;
    AnimBounds& b = anim_bounds_[static_cast<size_t>(anim_id)];
    if (b.valid) return b;
    const auto& seq = archive_->get_animation(static_cast<uint32_t>(anim_id));
    bool any = false;
    for (const auto& sub : seq.subitems) {
        for (const auto& f : sub.frames) {
            const auto& sp = archive_->get_sprite(f.sprite_index);
            const int32_t x0 = f.dx, y0 = f.dy;
            const int32_t x1 = f.dx + static_cast<int32_t>(sp.width), y1 = f.dy + static_cast<int32_t>(sp.height);
            if (!any) { b.x0 = x0; b.y0 = y0; b.x1 = x1; b.y1 = y1; any = true; }
            else { b.x0 = std::min(b.x0, x0); b.y0 = std::min(b.y0, y0); b.x1 = std::max(b.x1, x1); b.y1 = std::max(b.y1, y1); }
        }
    }
    b.valid = any;
    return b;
}

void Renderer::draw_template_world(int32_t anim_id, int32_t world_x, int32_t world_y, uint8_t color) {
    const AnimBounds& b = anim_bounds(anim_id);
    if (!b.valid) return;
    const LayoutRect view = world_view();
    if (camera_.zoom == zoom::kNormal) {
        const int32_t cam_x = static_cast<int32_t>(camera_.x);
        const int32_t cam_y = static_cast<int32_t>(camera_.y);
        if (world_x + b.x1 <= cam_x || world_x + b.x0 >= cam_x + view.w ||
            world_y + b.y1 <= cam_y || world_y + b.y0 >= cam_y + view.h) {
            return;
        }
        draw_template_screen(anim_id, view.x + (world_x - cam_x), view.y + (world_y - cam_y), color);
        return;
    }
    int32_t sx = 0;
    int32_t sy = 0;
    camera_.world_to_screen(world_x, world_y, sx, sy);
    if (sx + b.x1 <= view.x || sx + b.x0 >= view.x + view.w ||
        sy + b.y1 <= view.y || sy + b.y0 >= view.y + view.h) {
        return;
    }
    draw_template_screen(anim_id, sx, sy, color);
}

void Renderer::render_tile_grid(const ants::sim::Grid& grid, int32_t mouse_x, int32_t mouse_y) {
    if (!backend_) return;

    // (a debug aid on the screen: at a zoom a tile is about `ts` screen pixels (its outline is cut at the lattice line of its own edges, so that the outlines meet at a fractional zoom) and the
    // view shows `vis_w` x `vis_h` world pixels; at the zoom 1 these are the numbers it always had)
    const LayoutRect view = world_view();
    const int32_t ts = static_cast<int32_t>(static_cast<double>(TILE_SIZE) * static_cast<double>(camera_.zoom));
    const auto tile_outline = [&](int32_t col, int32_t row, int32_t sx, int32_t sy, int32_t inset) {
        int32_t ex = 0, ey = 0;
        camera_.world_to_screen((col + 1) * TILE_SIZE, (row + 1) * TILE_SIZE, ex, ey);
        return placed(sx + inset, sy + inset, std::max(1, ex - sx - 2 * inset), std::max(1, ey - sy - 2 * inset));
    };
    const int32_t vis_w = zoom::visible(view.w, camera_.zoom);
    const int32_t vis_h = zoom::visible(view.h, camera_.zoom);
    int32_t start_col = std::max(0, static_cast<int32_t>(camera_.x) / TILE_SIZE);
    int32_t end_col   = std::min(static_cast<int32_t>(grid.width()) - 1,
                                 (static_cast<int32_t>(camera_.x) + vis_w + 31) / TILE_SIZE);
    int32_t start_row = std::max(0, static_cast<int32_t>(camera_.y) / TILE_SIZE);
    int32_t end_row   = std::min(static_cast<int32_t>(grid.height()) - 1,
                                 (static_cast<int32_t>(camera_.y) + vis_h + 31) / TILE_SIZE);

    // Determine hovered tile under mouse
    int32_t hover_tx = -1;
    int32_t hover_ty = -1;
    if (view.contains(mouse_x, mouse_y)) {
        int32_t world_x = 0;
        int32_t world_y = 0;
        camera_.pick_ground_at_offset(mouse_x - view.x, mouse_y - view.y, world_x, world_y);
        hover_tx = std::clamp(world_x / TILE_SIZE, 0, static_cast<int32_t>(grid.width()) - 1);
        hover_ty = std::clamp(world_y / TILE_SIZE, 0, static_cast<int32_t>(grid.height()) - 1);
    } else {
        hover_tx = std::clamp(camera_.centre_world_x() / TILE_SIZE, 0, static_cast<int32_t>(grid.width()) - 1);
        hover_ty = std::clamp(camera_.centre_world_y() / TILE_SIZE, 0, static_cast<int32_t>(grid.height()) - 1);
    }

    // 1. Draw tile outline for each tile and coordinates in bottom-left of each tile
    for (int32_t r = start_row; r <= end_row; ++r) {
        for (int32_t c = start_col; c <= end_col; ++c) {
            int32_t sx = 0, sy = 0;
            camera_.world_to_screen(c * TILE_SIZE, r * TILE_SIZE, sx, sy);

            // Subtle semi-transparent tile outline
            const SDL_Rect tile_rect = tile_outline(c, r, sx, sy, 0);
            backend_->draw_rect(tile_rect, Color4u8{255, 255, 255, 75}, BlendMode::Blend);

            // Coordinates inside bottom-left of tile (a tile of half size has no room for them)
            if (ts >= TILE_SIZE) {
                std::string c_str = std::to_string(c) + "," + std::to_string(r);
                draw_text(c_str, sx + 3, sy + ts - 8, ants::assets::ColorRGBA{0, 0, 0, 180});
                draw_text(c_str, sx + 2, sy + ts - 9, ants::assets::ColorRGBA{255, 255, 200, 220});
            }
        }
    }

    // 2. Active hovered tile highlight
    if (hover_tx >= 0 && hover_ty >= 0) {
        int32_t hsx = 0, hsy = 0;
        camera_.world_to_screen(hover_tx * TILE_SIZE, hover_ty * TILE_SIZE, hsx, hsy);
        const SDL_Rect h1 = tile_outline(hover_tx, hover_ty, hsx, hsy, 0);
        backend_->draw_rect(h1, Color4u8{0, 255, 255, 255}, BlendMode::Blend);
        const SDL_Rect h2 = tile_outline(hover_tx, hover_ty, hsx, hsy, 1);
        backend_->draw_rect(h2, Color4u8{255, 255, 0, 220}, BlendMode::Blend);
    }

    // 3. Tile coordinates readout badge in the bottom left-hand corner of the playfield
    int32_t badge_x = view.x + 4;
    int32_t badge_y = view.y + view.h - 18;
    int32_t badge_w = 88;
    int32_t badge_h = 16;

    fill_rect(badge_x, badge_y, badge_w, badge_h, ants::assets::ColorRGBA{0, 0, 0, 210});
    draw_rect(badge_x, badge_y, badge_w, badge_h, ants::assets::ColorRGBA{0, 255, 255, 230});

    std::string badge_text = "X: " + std::to_string(hover_tx) + "  Y: " + std::to_string(hover_ty);
    draw_text(badge_text, badge_x + 6, badge_y + 4, ants::assets::ColorRGBA{255, 255, 255, 255});

    // 4. Units left in each food object (debug grid only), at the top-right of the anchor tile
    for (const auto& fo : grid.food_objects()) {
        if (fo.remaining == 0) continue;
        int32_t fsx = 0, fsy = 0;
        camera_.world_to_screen(static_cast<int32_t>(fo.col) * TILE_SIZE, static_cast<int32_t>(fo.row) * TILE_SIZE, fsx, fsy);
        if (fsx < -64 || fsx > view.w + 64 || fsy < -64 || fsy > view.h + 64) continue;

        std::string food_badge = std::to_string(fo.remaining);
        int32_t f_bw = static_cast<int32_t>(food_badge.length()) * 8 + 8;
        int32_t f_bh = 14;
        int32_t f_bx = fsx + ts - f_bw;
        int32_t f_by = fsy + 2;

        fill_rect(f_bx, f_by, f_bw, f_bh, ants::assets::ColorRGBA{0, 0, 0, 200});
        draw_rect(f_bx, f_by, f_bw, f_bh, ants::assets::ColorRGBA{255, 215, 0, 255});
        draw_text(food_badge, f_bx + 4, f_by + 2, ants::assets::ColorRGBA{255, 255, 100, 255});
    }
}


void Renderer::end_frame() {
    if (backend_) {
        if (!pending_screenshot_.empty()) {
            save_screenshot(pending_screenshot_);
            pending_screenshot_.clear();
        }
        if (pending_clipboard_screenshot_) {
            const bool with_cursor = pending_clipboard_with_cursor_;
            pending_clipboard_screenshot_ = false;
            pending_clipboard_with_cursor_ = true;
            const bool copied = copy_screenshot_to_clipboard();
            if (on_clipboard_screenshot_) {
                on_clipboard_screenshot_(copied, with_cursor);
            }
        }
#ifdef ANTS_ENABLE_SDL_TTF
        ++text_frame_counter_;
        if (text_frame_counter_ % 180 == 0 && text_cache_.size() > 64) {
            for (auto it = text_cache_.begin(); it != text_cache_.end(); ) {
                if (text_frame_counter_ - it->second.last_frame > 180) {
                    if (it->second.texture) {
                        backend_->destroy_texture(it->second.texture);
                    }
                    it = text_cache_.erase(it);
                } else {
                    ++it;
                }
            }
        }
#endif
        backend_->present();
    }
}

// ============================================================================
// IRenderer Interface Implementations
// ============================================================================

void Renderer::copy_scaled(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst, int32_t own_alpha) {
    const bool scaled = alpha_scale_ != 255;
    if (scaled) backend_->set_texture_alpha_mod(tex, scaled_alpha(static_cast<uint8_t>(own_alpha)));
    backend_->copy(tex, src, dst);
    if (scaled) backend_->set_texture_alpha_mod(tex, static_cast<uint8_t>(own_alpha));
}

void Renderer::draw_sprite(uint32_t sprite_id, int32_t x, int32_t y, bool mirrored) {
    if (!backend_ || !texture_cache_ || !archive_) return;
    const TextureHandle tex = texture_cache_->get_sprite_texture(sprite_id, mirrored, hud_team_id_);
    if (!tex) return;

    const auto& sp = mirrored ? archive_->get_mirrored_sprite(sprite_id) : archive_->get_sprite(sprite_id);
    if (sprite_id == 2599 && y == 160) {
        // Sprite 2599 (butdef3a.bmp): 3 padding rows of HUD green background index 11.
        // Clip top 3 rows and align at y = 163 to perfectly match butdef1a/2a without vertical jump or flash.
        SDL_Rect src = { 0, 3, static_cast<int>(sp.width), static_cast<int>(sp.height) - 3 };
        const SDL_Rect dst = placed(x, 163, static_cast<int>(sp.width), static_cast<int>(sp.height) - 3);
        copy_scaled(tex, &src, &dst);
        return;
    }
    const SDL_Rect dst = placed(x, y, static_cast<int>(sp.width), static_cast<int>(sp.height));
    copy_scaled(tex, nullptr, &dst);
}

// A part of a sprite, scaled to a rectangle (IRenderer::draw_sprite_region): the frame of the match screen is drawn in parts, and a part that is one column or one row wide is
// repeated over the whole width or height of its rectangle. The scaling is SDL's with the "nearest" filter, so a repeated line is exactly that line.
void Renderer::draw_sprite_region(uint32_t sprite_id, int32_t x, int32_t y, int32_t w, int32_t h, int32_t sx, int32_t sy, int32_t sw, int32_t sh) {
    if (!backend_ || !texture_cache_ || !archive_ || w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return;
    const TextureHandle tex = texture_cache_->get_sprite_texture(sprite_id, false, hud_team_id_);
    if (!tex) return;
    const SDL_Rect src = {sx, sy, sw, sh};
    const SDL_Rect dst = placed(x, y, w, h);
    copy_scaled(tex, &src, &dst);
}

void Renderer::draw_rgba_image(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba) {
    draw_rgba_image_cached(x, y, w, h, rgba, 0u);
}

void Renderer::draw_rgba_image_cached(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba, uint64_t revision) {
    if (!backend_ || !rgba || w <= 0 || h <= 0) return;
    bool recreated = false;
    if (!rgba_texture_ || rgba_texture_w_ != w || rgba_texture_h_ != h) {
        if (rgba_texture_) backend_->destroy_texture(rgba_texture_);
        rgba_texture_ = backend_->create_texture_rgba(w, h, TextureAccess::Streaming);
        rgba_texture_w_ = w;
        rgba_texture_h_ = h;
        rgba_texture_rev_ = 0u;
        recreated = true;
    }
    if (!rgba_texture_) return;
    if (recreated || revision == 0u || revision != rgba_texture_rev_) {
        const bool updated = backend_->update_texture_rgba(rgba_texture_, rgba, w * 4);
        rgba_texture_rev_ = updated ? revision : 0u;
    }
    const SDL_Rect dst = placed(x, y, w, h);
    backend_->copy(rgba_texture_, nullptr, &dst);
}

// A picture with see-through pixels (draw_rgba_blended): one small texture for each different picture, made when it is first drawn and found again by what it holds (a texture that several draws of one
// frame share must not be changed in between: the card draws the commands later), kept until the renderer closes. A window shows about thirty pictures.
void Renderer::draw_rgba_blended(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba) {
    if (!backend_ || !rgba || w <= 0 || h <= 0) return;
    uint64_t key = 1469598103934665603ull ^ (static_cast<uint64_t>(static_cast<uint32_t>(w)) << 32) ^ static_cast<uint32_t>(h);
    for (size_t i = 0, n = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u; i < n; ++i) key = (key ^ rgba[i]) * 1099511628211ull;
    auto it = blend_textures_.find(key);
    if (it == blend_textures_.end()) {
        if (blend_textures_.size() >= 256) {
            for (auto& pair : blend_textures_) backend_->destroy_texture(pair.second);
            blend_textures_.clear();
        }
        const TextureHandle tex = backend_->create_texture_rgba(w, h, TextureAccess::Static, rgba, w * 4);
        if (!tex) return;
        backend_->set_texture_blend_mode(tex, BlendMode::Blend);
        it = blend_textures_.emplace(key, tex).first;
    }
    const SDL_Rect dst = placed(x, y, w, h);
    copy_scaled(it->second, nullptr, &dst);
}

void Renderer::draw_rgba_scaled_blended(int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                                        int32_t tex_w, int32_t tex_h,
                                        const uint8_t* rgba,
                                        uint64_t revision,
                                        uint32_t slot) {
    if (!backend_ || !rgba || dw <= 0 || dh <= 0 || tex_w <= 0 || tex_h <= 0) return;
    ScaledRgbaSlot& entry = scaled_rgba_slots_[slot];
    bool recreated = false;
    if (!entry.texture || entry.w != tex_w || entry.h != tex_h) {
        if (entry.texture) backend_->destroy_texture(entry.texture);
        entry.texture = backend_->create_texture_rgba(tex_w, tex_h, TextureAccess::Streaming);
        entry.w = tex_w;
        entry.h = tex_h;
        entry.rev = 0u;
        recreated = true;
        if (entry.texture) {
            backend_->set_texture_blend_mode(entry.texture, BlendMode::Blend);
            backend_->set_texture_scale_mode(entry.texture, ScaleMode::Linear);
        }
    }
    if (!entry.texture) return;
    if (recreated || revision == 0u || revision != entry.rev) {
        const bool updated = backend_->update_texture_rgba(entry.texture, rgba, tex_w * 4);
        entry.rev = updated ? revision : 0u;
    }
    const SDL_Rect dst = placed(dx, dy, dw, dh);
    copy_scaled(entry.texture, nullptr, &dst);
}

void Renderer::draw_named_sprite(const std::string& name, int32_t x, int32_t y, bool mirrored) {
    if (!backend_ || !texture_cache_ || !archive_) return;
    int32_t sid = archive_->find_sprite_id(name);
    if (sid < 0) sid = archive_->find_sprite_id(name + ".bmp");
    if (sid >= 0) {
        draw_sprite(static_cast<uint32_t>(sid), x, y, mirrored);
    }
}

void Renderer::fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) {
    if (!backend_) return;
    color.a = scaled_alpha(color.a);
    const SDL_Rect rect = placed(x, y, w, h);
    backend_->fill_rect(rect, Color4u8{color.r, color.g, color.b, color.a}, color.a < 255 ? BlendMode::Blend : BlendMode::None);
}

void Renderer::set_clip_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!backend_) return;
    const SDL_Rect clip = placed(x, y, w, h);
    backend_->set_clip_rect(&clip);
}

void Renderer::clear_clip_rect() {
    if (!backend_) return;
    restore_clip();
}

void Renderer::draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) {
    if (!backend_) return;
    color.a = scaled_alpha(color.a);
    const SDL_Rect rect = placed(x, y, w, h);
    backend_->draw_rect(rect, Color4u8{color.r, color.g, color.b, color.a}, color.a < 255 ? BlendMode::Blend : BlendMode::None);
}

TextureHandle Renderer::ensure_gradient_texture(bool vertical, bool reverse) {
    const size_t idx = (vertical ? 2u : 0u) + (reverse ? 1u : 0u);
    if (gradient_textures_[idx]) return gradient_textures_[idx];
    if (!backend_) return TextureHandle{};

    constexpr int32_t kSteps = 256;
    std::array<uint8_t, static_cast<size_t>(kSteps) * 4u> rgba{};
    for (int32_t i = 0; i < kSteps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSteps - 1);
        const float f = reverse ? t : (1.0f - t);
        const uint8_t alpha = static_cast<uint8_t>(std::lround(255.0f * f * f));
        const size_t off = static_cast<size_t>(i) * 4u;
        rgba[off + 0u] = 255u;
        rgba[off + 1u] = 255u;
        rgba[off + 2u] = 255u;
        rgba[off + 3u] = alpha;
    }

    const int32_t tex_w = vertical ? 1 : kSteps;
    const int32_t tex_h = vertical ? kSteps : 1;
    const TextureHandle tex = backend_->create_texture_rgba(tex_w, tex_h, TextureAccess::Static, rgba.data(), tex_w * 4);
    if (!tex) return TextureHandle{};
    backend_->set_texture_blend_mode(tex, BlendMode::Blend);
    backend_->set_texture_scale_mode(tex, ScaleMode::Linear);
    gradient_textures_[idx] = tex;
    return tex;
}

void Renderer::draw_gradient(int32_t x, int32_t y, int32_t w, int32_t h,
                             ants::assets::ColorRGBA color, bool vertical, bool reverse) {
    if (!backend_ || w <= 0 || h <= 0) return;
    const uint8_t alpha = scaled_alpha(color.a);
    if (alpha == 0) return;
    const TextureHandle tex = ensure_gradient_texture(vertical, reverse);
    if (!tex) return;
    backend_->set_texture_color_mod(tex, color.r, color.g, color.b);
    backend_->set_texture_alpha_mod(tex, alpha);
    const SDL_Rect dst = placed(x, y, w, h);
    backend_->copy(tex, nullptr, &dst);
}

void Renderer::draw_gradient_h(int32_t x, int32_t y, int32_t w, int32_t h,
                               ants::assets::ColorRGBA color, bool reverse) {
    draw_gradient(x, y, w, h, color, false, reverse);
}

void Renderer::draw_gradient_v(int32_t x, int32_t y, int32_t w, int32_t h,
                               ants::assets::ColorRGBA color, bool reverse) {
    draw_gradient(x, y, w, h, color, true, reverse);
}

// The screenshot is the picture as the window shows it: the canvas scaled into the window (CanvasLayout::fit), without the black bars around it.
bool Renderer::save_screenshot(const std::string& path) {
    if (!backend_) return false;
    int32_t out_w = 0, out_h = 0;
    backend_->get_output_size(out_w, out_h);
    if (out_w <= 0 || out_h <= 0) { out_w = canvas_w_; out_h = canvas_h_; }
    const CanvasFit fit = CanvasLayout{canvas_w_, canvas_h_}.fit(out_w, out_h);
    const SDL_Rect area = { fit.viewport.x, fit.viewport.y, fit.viewport.w, fit.viewport.h };
    if (area.w <= 0 || area.h <= 0) return false;

    std::vector<uint8_t> rgba(static_cast<size_t>(area.w) * static_cast<size_t>(area.h) * 4u, 0);
    if (!backend_->read_pixels_rgba(&area, rgba.data(), area.w * 4)) {
        return false;
    }

    if (path.size() >= 4 && path.substr(path.size() - 4) == ".png") {
        std::vector<uint8_t> rgb(static_cast<size_t>(area.w) * static_cast<size_t>(area.h) * 3u);
        for (size_t i = 0, n = static_cast<size_t>(area.w) * static_cast<size_t>(area.h); i < n; ++i) {
            rgb[i * 3u + 0u] = rgba[i * 4u + 0u];
            rgb[i * 3u + 1u] = rgba[i * 4u + 1u];
            rgb[i * 3u + 2u] = rgba[i * 4u + 2u];
        }
        const std::string png = encode_png_rgb(rgb.data(), area.w, area.h);
        if (png.empty()) return false;
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(png.data(), static_cast<std::streamsize>(png.size()));
        return static_cast<bool>(out);
    }

    SDL_Surface* surf = SDL_CreateSurfaceFrom(area.w, area.h, SDL_PIXELFORMAT_RGBA32, rgba.data(), area.w * 4);
    if (!surf) return false;
    const bool ok = SDL_SaveBMP(surf, path.c_str());
    SDL_DestroySurface(surf);
    return ok;
}

bool Renderer::copy_screenshot_to_clipboard() {
#if defined(_WIN32)
    if (!backend_) return false;
    int32_t out_w = 0, out_h = 0;
    backend_->get_output_size(out_w, out_h);
    if (out_w <= 0 || out_h <= 0) { out_w = canvas_w_; out_h = canvas_h_; }
    const CanvasFit fit = CanvasLayout{canvas_w_, canvas_h_}.fit(out_w, out_h);
    const SDL_Rect area = { fit.viewport.x, fit.viewport.y, fit.viewport.w, fit.viewport.h };
    if (area.w <= 0 || area.h <= 0) return false;

    const size_t w = static_cast<size_t>(area.w);
    const size_t h = static_cast<size_t>(area.h);
    std::vector<uint8_t> rgba(w * h * 4u, 0u);
    if (!backend_->read_pixels_rgba(&area, rgba.data(), area.w * 4)) {
        return false;
    }

    // Standard bottom-up 32-bit BGRA CF_DIB works natively with Windows Clipboard, Chat, Discord, Paint, and Snipping Tool.
    const size_t pixel_bytes = w * h * 4u;
    const size_t total_bytes = sizeof(BITMAPINFOHEADER) + pixel_bytes;
    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, total_bytes);
    if (hmem == nullptr) return false;
    auto* dst = static_cast<uint8_t*>(GlobalLock(hmem));
    if (dst == nullptr) {
        GlobalFree(hmem);
        return false;
    }

    BITMAPINFOHEADER bih{};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = static_cast<LONG>(area.w);
    bih.biHeight = static_cast<LONG>(area.h);  // positive = bottom-up DIB (maximally compatible)
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = static_cast<DWORD>(pixel_bytes);
    std::memcpy(dst, &bih, sizeof(bih));

    uint8_t* dib_px = dst + sizeof(BITMAPINFOHEADER);
    const size_t row_bytes = w * 4u;
    for (size_t row = 0u; row < h; ++row) {
        const uint8_t* src_row = rgba.data() + (h - 1u - row) * row_bytes;
        uint8_t* dst_row = dib_px + row * row_bytes;
        for (size_t col = 0u; col < w; ++col) {
            const size_t o = col * 4u;
            dst_row[o + 0u] = src_row[o + 2u];  // B
            dst_row[o + 1u] = src_row[o + 1u];  // G
            dst_row[o + 2u] = src_row[o + 0u];  // R
            dst_row[o + 3u] = 255u;             // opaque alpha for clipboard viewers
        }
    }
    GlobalUnlock(hmem);

    if (!OpenClipboard(nullptr)) {
        GlobalFree(hmem);
        return false;
    }
    EmptyClipboard();
    if (SetClipboardData(CF_DIB, hmem) == nullptr) {
        CloseClipboard();
        GlobalFree(hmem);
        return false;
    }
    CloseClipboard();
    return true;
#else
    return false;
#endif
}

} // namespace ants::app
