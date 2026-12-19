// Renderer::render_world_image: the whole world of a level, drawn once by the game's own world drawing (Renderer::render_world) into render-target textures and read back as one image.
// It is what the wide setup screen's map preview is made from (map_preview.hpp); nothing of the match that may be running changes (see the declaration).
#include <algorithm>
#include <cstring>
#include <functional>
#include <utility>

#include "ants_app/renderer.hpp"

namespace ants::app {

namespace {

// A world that does not fit one render target is drawn in windows: `kTileContent` pixels of the world that the tile keeps, `kTileOverscan` pixels of the neighbours around them that are cut
// off again (the original draws an object when its anchor is within three cells of the view, so an object that crosses a seam is drawn by the tile that holds its anchor and, because the
// overscan is eight cells, by the neighbour too)
constexpr int32_t kTileContent = 1536;
constexpr int32_t kTileOverscan = 256;
constexpr int32_t kDefaultMaxSide = kTileContent + 2 * kTileOverscan;       // 2048: one target of this size is made on any device that has render targets at all
// The image of the whole world is held in memory (RGBA8): a world of more than 2^25 pixels (a map of 181 x 181 cells, 134 MB) is not drawn
constexpr int64_t kMaxWorldPixels = int64_t{1} << 25;
// The map view of every layout is at least the original's 442 x 440 (ScreenLayout::with_size never goes below the original's screen)
constexpr int32_t kMinViewW = ScreenLayout::kClassicViewW;
constexpr int32_t kMinViewH = ScreenLayout::kClassicViewH;

}  // namespace

void Renderer::swap_level_state(LevelState& o) noexcept {
    std::swap(map_width_, o.map_width);
    std::swap(map_height_, o.map_height);
    std::swap(scene_cache_, o.scene_cache);
    anim_bounds_.swap(o.anim_bounds);
    anim_frame_stamp_.swap(o.anim_frame_stamp);
    anim_frame_cache_.swap(o.anim_frame_cache);
    std::swap(map_epoch_ms_, o.map_epoch_ms);
    std::swap(template_now_ms_, o.template_now_ms);
    std::swap(anim_id_plus_, o.anim_id_plus);
    std::swap(anim_id_minus_, o.anim_id_minus);
    for (int d = 0; d < 10; ++d) std::swap(anim_id_digit_[d], o.anim_id_digit[d]);
}

bool Renderer::render_world_image(const ants::assets::LevelData& level, const ants::sim::WorldState& world, const ants::sim::Grid& grid, WorldImage& out, std::string* why, int32_t max_side) {
    out = WorldImage{};
    auto fail = [&](const std::string& reason) {
        if (why != nullptr) *why = reason;
        return false;
    };
    if (!backend_ || archive_ == nullptr) return fail("the renderer is not up");
    // Match MapSelect3D's fallback to a terrain preview when sprite pixels are unavailable.
    if (is_view_3d_active() && archive_->is_metadata_only()) {
        return fail("metadata-only archive has no 2D sprite pixels");
    }
    if (!backend_->supports_render_targets()) return fail("the device has no render targets");
    const int64_t cols = level.width();
    const int64_t rows = level.height();
    if (cols <= 0 || rows <= 0 || cols > 4096 || rows > 4096) return fail("the level has no usable size");
    const int64_t world_w = cols * TILE_SIZE;
    const int64_t world_h = rows * TILE_SIZE;
    if (world_w * world_h > kMaxWorldPixels) return fail("the world is too big to be drawn as one image");

    // how big a target may be: the device's limit, the caller's, and 2048
    int64_t limit = kDefaultMaxSide;
    if (backend_->max_texture_width() > 0) limit = std::min<int64_t>(limit, backend_->max_texture_width());
    if (backend_->max_texture_height() > 0) limit = std::min<int64_t>(limit, backend_->max_texture_height());
    if (max_side > 0) limit = std::min<int64_t>(limit, max_side);
    const bool whole = world_w <= limit && world_h <= limit;
    const int64_t content = whole ? 0 : limit - 2 * kTileOverscan;
    if (!whole && content < 64) return fail("the device's render targets are too small");

    WorldImage image;
    image.width = static_cast<int32_t>(world_w);
    image.height = static_cast<int32_t>(world_h);
    image.rgba.assign(static_cast<size_t>(world_w * world_h) * 4u, 0);          // (the one big allocation is made before anything of the live game is touched)

    // what the live game has: put back when this function ends, however it ends. render_world itself changes more than set_level does: the selection markers' clocks (the ears of the
    // selected ants, the hill's brackets) restart when nothing is selected, and the queues are rebuilt; all of it is kept.
    LevelState live;
    swap_level_state(live);
    const ScreenLayout saved_layout = layout_;
    const ViewportCamera saved_camera = camera_;
    const LayoutRect saved_picture = picture_;
    const bool saved_inset = picture_inset_;
    const LayoutPoint saved_origin = origin_;
    const uint8_t saved_alpha = alpha_scale_;
    const bool saved_force_target = force_world_target_;                       // (the zoom's state: the camera's zoom is part of saved_camera; the world pass's own state, in_world_target_ and pass_, is idle between frames)
    const uint8_t saved_team = hud_team_id_;
    const uint32_t saved_sub_tick = sub_tick_ms_;
    const SceneSelectionClocks saved_clocks = selection_clocks_;
    const bool saved_in_world_image = in_world_image_;
    const render3d::FlyoverCamera3D saved_flyover = flyover_camera_;
    const TextureHandle previous_target = backend_->get_render_target();
    TextureHandle target{};
    struct PutBack {
        std::function<void()> action;
        ~PutBack() { action(); }
    } put_back{[&]() {
        backend_->set_render_target(previous_target);
        if (target) backend_->destroy_texture(target);
        scene_list_.clear();
        swap_level_state(live);
        layout_ = saved_layout;
        camera_ = saved_camera;
        picture_ = saved_picture;
        picture_inset_ = saved_inset;
        origin_ = saved_origin;
        alpha_scale_ = saved_alpha;
        force_world_target_ = saved_force_target;
        hud_team_id_ = saved_team;
        sub_tick_ms_ = saved_sub_tick;
        selection_clocks_ = saved_clocks;
        in_world_image_ = saved_in_world_image;
        flyover_camera_ = saved_flyover;
        restore_clip();
    }};

    // the level as a new match sets it up, at the clock's start (every template shows its first frame: the same picture every time)
    in_world_image_ = true;
    flyover_camera_ = render3d::FlyoverCamera3D{};
    alpha_scale_ = 255;
    set_level(level);
    template_now_ms_ = 0;
    ++frame_counter_;
    hud_team_id_ = 0;
    origin_ = LayoutPoint{};
    picture_inset_ = false;
    force_world_target_ = false;                                           // the preview is the zoom 1 picture whatever the live game's zoom is (camera_.zoom is set below, with the camera)

    bool ok = true;
    std::string reason;
    int64_t target_w = 0;
    int64_t target_h = 0;
    std::vector<uint8_t> tile_pixels;
    const int64_t step = whole ? world_w : content;
    const int64_t step_y = whole ? world_h : content;
    for (int64_t ty = 0; ok && ty < world_h; ty += step_y) {
        for (int64_t tx = 0; ok && tx < world_w; tx += step) {
            const int64_t keep_w = std::min(step, world_w - tx);              // the part of the world that this tile keeps
            const int64_t keep_h = std::min(step_y, world_h - ty);
            const int64_t over = whole ? 0 : kTileOverscan;
            const int64_t view_w = std::max<int64_t>(keep_w + 2 * over, kMinViewW);
            const int64_t view_h = std::max<int64_t>(keep_h + 2 * over, kMinViewH);
            if (!target || target_w != view_w || target_h != view_h) {
                if (target) backend_->destroy_texture(target);
                target = backend_->create_texture_rgba(static_cast<int32_t>(view_w), static_cast<int32_t>(view_h), TextureAccess::Target);
                target_w = view_w;
                target_h = view_h;
                if (!target) {
                    ok = false;
                    reason = std::string("the offscreen target could not be made: ") + backend_->last_error();
                    break;
                }
            }
            if (!backend_->set_render_target(target)) {
                ok = false;
                reason = std::string("the offscreen target could not be set: ") + backend_->last_error();
                break;
            }
            // the window of the world: the map view is the whole target, its top left corner is the world pixel (tx - over, ty - over)
            ScreenLayout layout = ScreenLayout::with_size(static_cast<int32_t>(view_w) + (ScreenLayout::kClassicWidth - kMinViewW), static_cast<int32_t>(view_h) + (ScreenLayout::kClassicHeight - kMinViewH));
            layout.view_x = 0;
            layout.view_y = 0;
            layout_ = layout;
            camera_.set_view(layout.view());
            camera_.zoom = zoom::kNormal;                                  // (a zoomed live camera must not make the preview a zoomed picture: the live one is put back with saved_camera)
            camera_.centre_small_maps = false;
            camera_.x = static_cast<float>(tx - over);
            camera_.y = static_cast<float>(ty - over);
            camera_.world_x = static_cast<int32_t>(camera_.x);
            camera_.world_y = static_cast<int32_t>(camera_.y);
            picture_ = LayoutRect{0, 0, static_cast<int32_t>(view_w), static_cast<int32_t>(view_h)};
            backend_->set_clip_rect(nullptr);
            backend_->clear(0, 0, 0, 255);
            render_world(world, grid, -1, {}, false, false, -1, -1, -1, 0.0f);

            // read the part that the tile keeps
            const SDL_Rect keep{static_cast<int>(over), static_cast<int>(over), static_cast<int>(keep_w), static_cast<int>(keep_h)};
            if (whole) {
                if (!backend_->read_pixels_rgba(&keep, image.rgba.data(), static_cast<int32_t>(keep_w * 4))) {
                    ok = false;
                    reason = std::string("the offscreen image could not be read back: ") + backend_->last_error();
                }
            } else {
                tile_pixels.resize(static_cast<size_t>(keep_w * keep_h) * 4u);
                if (!backend_->read_pixels_rgba(&keep, tile_pixels.data(), static_cast<int32_t>(keep_w * 4))) {
                    ok = false;
                    reason = std::string("the offscreen image could not be read back: ") + backend_->last_error();
                } else {
                    for (int64_t row = 0; row < keep_h; ++row) {
                        std::memcpy(&image.rgba[static_cast<size_t>((ty + row) * world_w + tx) * 4u], &tile_pixels[static_cast<size_t>(row * keep_w) * 4u], static_cast<size_t>(keep_w) * 4u);
                    }
                }
            }
        }
    }
    if (!ok) return fail(reason);
    // the image is opaque (the target was cleared to opaque black and every sprite is blended over it): make sure of it for a device whose target has no alpha channel
    for (size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 255;
    out = std::move(image);
    return true;
}

}  // namespace ants::app
