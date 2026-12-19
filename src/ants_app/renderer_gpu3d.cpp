// Epic #339 Stage 2 Milestone C: Renderer side of the live 3D world on the SDL_GPU RHI.
// The world is recorded on SdlGpu2dBackend's own device into its HUD canvas (begin_external_target), so the
// 3D world, the 2D HUD drawn after it, mouse picking and screenshots all share one native swapchain.

#include <iostream>

#include "ants_app/render3d/gpu3d_world.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/render_backend_gpu.hpp"
#include "ants_app/renderer.hpp"

namespace ants::app {
namespace {

float sample_gpu_world_elevation(const void* ctx, float wx_tiles, float wz_tiles) noexcept {
    const auto* g3d = static_cast<const render3d::gpu::Gpu3DWorldRenderer*>(ctx);
    return g3d != nullptr ? g3d->sample_sim_elevation(wx_tiles, wz_tiles) : 0.0f;
}

}  // namespace

bool Renderer::gpu_world_3d_ready() const noexcept {
    return view_3d_active_ && gpu_world_3d_ && gpu_world_3d_->initialized() && backend_ &&
           backend_->kind() == BackendKind::Gpu2d;
}

bool Renderer::has_3d_overlay_projection() const noexcept {
    return renderer_3d_ != nullptr || gpu_world_3d_ready();
}

render3d::OverlayProjection::Point Renderer::overlay_ant_point_3d(uint32_t id, int32_t px, int32_t py) const noexcept {
    if (renderer_3d_) return renderer_3d_->ant_point(id, px, py);
    if (gpu_world_3d_) return gpu_world_3d_->ant_point(id, px, py);
    return render3d::OverlayProjection::Point{0.0f, 0.0f};
}

render3d::OverlayProjection::Point Renderer::overlay_ground_point_3d(int32_t px, int32_t py) const noexcept {
    if (renderer_3d_) return renderer_3d_->ground_point(px, py);
    if (gpu_world_3d_) return gpu_world_3d_->ground_point(px, py);
    return render3d::OverlayProjection::Point{0.0f, 0.0f};
}

void Renderer::render_world_gpu3d(const ants::sim::WorldState& world, const ants::sim::Grid& grid,
                                  const LayoutRect& covered) {
    (void)covered;
    if (!gpu_world_3d_ready()) return;
    auto* gpu = static_cast<SdlGpu2dBackend*>(backend_.get());
    int32_t tex_w = 0;
    int32_t tex_h = 0;
    SDL_GPUTexture* canvas = gpu->begin_external_target(tex_w, tex_h);
    if (canvas == nullptr || tex_w <= 0 || tex_h <= 0) return;

    const bool flyover = flyover_camera_.active;
    render3d::gpu::Gpu3DWorldView v{};
    v.canvas_w = canvas_w_;
    v.canvas_h = canvas_h_;
    v.picture = picture_;
    v.view_x = flyover ? 0 : camera_.view_x;
    v.view_y = flyover ? 0 : camera_.view_y;
    v.viewport_w = flyover ? picture_.w : camera_.viewport_w;
    v.viewport_h = flyover ? picture_.h : camera_.viewport_h;
    v.cam_x_px = camera_.x;
    v.cam_y_px = camera_.y;
    v.zoom = camera_.zoom;
    v.hud_team_id = hud_team_id_;
    v.time_sec = static_cast<float>(template_now_ms_) * 0.001f;
    v.render_scale = render_scale_3d_;
    v.shadows = shadows_enabled_3d_;
    v.flyover = flyover_camera_;

    render3d::gpu::Gpu3DCompositeTarget target{};
    target.texture = canvas;
    target.format = SdlGpu2dBackend::canvas_format();
    target.tex_w = tex_w;
    target.tex_h = tex_h;
    if (!gpu_world_3d_->render_world(world, grid, scene_list_, archive_, v, target)) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            std::cerr << "[Renderer] SDL_GPU 3D world frame failed: " << gpu_world_3d_->last_error() << std::endl;
        }
    }

    camera_.decks = grid.canyon() ? grid.platforms() : decltype(camera_.decks){};
    if (gpu_world_3d_->has_sim_elevation()) {
        camera_.elevation_sampler = &sample_gpu_world_elevation;
        camera_.elevation_ctx = gpu_world_3d_.get();
        camera_.elevation_lift = render3d::kLift;
    } else {
        camera_.elevation_sampler = nullptr;
        camera_.elevation_ctx = nullptr;
    }
}

}  // namespace ants::app
