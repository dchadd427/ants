#pragma once

// SdlGpu2dBackend (Epic #339 Stage 2): native SDL3 SDL_GPU 2D rendering backend targeting
// Direct3D 12 (DXIL on Windows), Metal (MSL on macOS), and Vulkan (SPIR-V on Linux/Windows)
// behind the existing IRenderBackend2D contract.

#include "ants_app/render_backend.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ants::app {

/// Pure shader-format selection result (unit-testable headlessly without a GPU device).
struct GpuShaderSelection {
    SDL_GPUShaderFormat format{0};
    const uint8_t* vs_code{nullptr};
    size_t vs_size{0};
    const uint8_t* ps_code{nullptr};
    size_t ps_size{0};
    const char* vs_entry{"vs_main"};
    const char* ps_entry{"ps_main"};

    constexpr bool valid() const noexcept {
        return format != 0 && vs_code != nullptr && vs_size > 0 && ps_code != nullptr && ps_size > 0;
    }
};

class SdlGpu2dBackend final : public IRenderBackend2D {
public:
    SdlGpu2dBackend() = default;
    ~SdlGpu2dBackend() override;

    SdlGpu2dBackend(const SdlGpu2dBackend&) = delete;
    SdlGpu2dBackend& operator=(const SdlGpu2dBackend&) = delete;

    /// Selects the highest-priority embedded shader format supported by a GPU device mask.
    static GpuShaderSelection select_shader_format(SDL_GPUShaderFormat supported_formats) noexcept;

    /// All shader formats bundled in gpu2d_shaders.inc (DXIL + SPIR-V + MSL).
    static constexpr SDL_GPUShaderFormat supported_shader_formats() noexcept {
        return SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL;
    }

    bool init(SDL_Window* window, const char* preferred_driver = nullptr, bool debug_mode = false);
    void shutdown();

    /// Active SDL_GPU driver name (e.g. "direct3d12", "vulkan", "metal"), or empty if uninitialized.
    const std::string& driver_name() const noexcept { return driver_name_; }
    SDL_GPUShaderFormat active_shader_format() const noexcept { return active_shader_format_; }

    BackendKind kind() const noexcept override { return BackendKind::Gpu2d; }
    bool is_software() const noexcept override { return false; }
    bool supports_render_targets() const noexcept override { return device_ != nullptr; }
    int32_t max_texture_width() const noexcept override { return max_tex_size_; }
    int32_t max_texture_height() const noexcept override { return max_tex_size_; }
    SDL_GPUDevice* gpu_device() const noexcept override { return device_; }
    const std::string& last_error() const noexcept override { return last_error_; }
    bool handles_event_scaling() const noexcept override { return false; }

    void set_logical_size(int32_t w, int32_t h) override;
    void get_logical_size(int32_t& w, int32_t& h) const noexcept override;
    void get_output_size(int32_t& out_w, int32_t& out_h) const noexcept override;
    void get_window_size(int32_t& win_w, int32_t& win_h) const noexcept override;
    void window_to_logical(float win_x, float win_y, float& log_x, float& log_y) const noexcept override;
    void logical_to_window(float log_x, float log_y, int32_t& win_x, int32_t& win_y) const noexcept override;

    TextureHandle create_texture_rgba(int32_t w, int32_t h, TextureAccess access,
                                      const uint8_t* rgba_pixels = nullptr, int32_t pitch = 0) override;
    TextureHandle create_texture_from_surface(SDL_Surface* surface) override;
    void destroy_texture(TextureHandle tex) override;
    bool update_texture_rgba(TextureHandle tex, const uint8_t* rgba_pixels, int32_t pitch) override;
    void set_texture_blend_mode(TextureHandle tex, BlendMode mode) override;
    void set_texture_scale_mode(TextureHandle tex, ScaleMode mode) override;
    void set_texture_color_mod(TextureHandle tex, uint8_t r, uint8_t g, uint8_t b) override;
    void set_texture_alpha_mod(TextureHandle tex, uint8_t a) override;

    bool set_render_target(TextureHandle target) override;
    TextureHandle get_render_target() const noexcept override { return current_target_; }
    void set_clip_rect(const SDL_Rect* rect) override;
    bool is_clip_enabled() const noexcept override;
    SDL_Rect get_clip_rect() const noexcept override;

    void clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) override;
    void fill_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) override;
    void fill_rect_offset(const SDL_Rect& rect, float dx, float dy, Color4u8 color, BlendMode blend) override;
    void draw_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) override;
    void draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, Color4u8 color, BlendMode blend) override;
    void draw_point(int32_t x, int32_t y, Color4u8 color, BlendMode blend) override;
    void copy(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst) override;
    void copy_f(TextureHandle tex, const SDL_Rect* src, const SDL_FRect* dst) override;
    bool read_pixels_rgba(const SDL_Rect* area, uint8_t* out_rgba, int32_t pitch) override;
    void flush_batch() override { flush(); }
    void set_present_sync(bool sync) override { present_sync_ = sync; }
    void set_opaque_backbuffer_alpha(bool opaque) noexcept override { opaque_backbuffer_alpha_ = opaque; }
    bool opaque_backbuffer_alpha() const noexcept override { return opaque_backbuffer_alpha_; }
    bool set_swap_interval(int32_t interval) override;
    int32_t swap_interval() const noexcept override { return swap_interval_; }
    void present() override;

    /// Epic #339 Stage 2B: the 3D RHI (render3d::gpu::Gpu3DDevice::attach) shares this backend's device.
    /// Flushes pending 2D batches and returns the active color target (the HUD canvas, or the bound
    /// TextureAccess::Target texture) so 3D passes composite into it before the HUD draws on top and
    /// present() blits one canvas to one native swapchain. Returns nullptr when unavailable.
    SDL_GPUTexture* begin_external_target(int32_t& out_w, int32_t& out_h);
    static constexpr SDL_GPUTextureFormat canvas_format() noexcept { return SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; }

private:
    struct GpuTexture {
        SDL_GPUTexture* gpu_tex{nullptr};
        int32_t w{0};
        int32_t h{0};
        TextureAccess access{TextureAccess::Static};
        BlendMode blend{BlendMode::None};
        ScaleMode scale{ScaleMode::Nearest};
        uint8_t r{255};
        uint8_t g{255};
        uint8_t b{255};
        uint8_t a{255};
        bool clip_enabled{false};
        SDL_Rect clip_rect{0, 0, 0, 0};
    };

    struct Vertex {
        float x;
        float y;
        float u;
        float v;
        float r;
        float g;
        float b;
        float a;
    };

    struct Uniforms {
        float proj_w;
        float proj_h;
        float flip_y;
        float pad;
    };

    bool create_pipelines();
    bool ensure_canvas_texture();
    bool ensure_vertex_capacity(size_t byte_size);
    bool upload_texture_data(SDL_GPUTexture* dst_tex, int32_t w, int32_t h,
                             const uint8_t* rgba_pixels, int32_t pitch);
    void push_quad(SDL_GPUTexture* tex, BlendMode blend, ScaleMode scale,
                   float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1,
                   Color4u8 color);
    void compute_viewport_and_scissor(int32_t target_w, int32_t target_h,
                                      int32_t& proj_w, int32_t& proj_h,
                                      SDL_GPUViewport& vp, SDL_Rect& scissor) const noexcept;
    void flush();
    GpuTexture* find_texture(TextureHandle h) noexcept;
    const GpuTexture* find_texture(TextureHandle h) const noexcept;
    SDL_GPUTexture* active_color_target(int32_t& out_w, int32_t& out_h);

    SDL_Window* window_{nullptr};
    SDL_GPUDevice* device_{nullptr};
    bool window_claimed_{false};
    std::string driver_name_;
    SDL_GPUShaderFormat active_shader_format_{0};
    int32_t max_tex_size_{8192};
    int32_t logical_w_{0};
    int32_t logical_h_{0};

    SDL_GPUGraphicsPipeline* pipeline_none_{nullptr};
    SDL_GPUGraphicsPipeline* pipeline_blend_{nullptr};
    SDL_GPUGraphicsPipeline* pipeline_add_{nullptr};
    SDL_GPUSampler* sampler_nearest_{nullptr};
    SDL_GPUSampler* sampler_linear_{nullptr};
    SDL_GPUTexture* white_tex_{nullptr};

    SDL_GPUTexture* canvas_tex_{nullptr};
    int32_t canvas_w_{0};
    int32_t canvas_h_{0};

    SDL_GPUBuffer* vertex_buf_{nullptr};
    SDL_GPUTransferBuffer* vertex_xfer_{nullptr};
    size_t vertex_cap_bytes_{0u};

    uint64_t next_id_{1};
    std::unordered_map<uint64_t, GpuTexture> textures_;
    TextureHandle current_target_{0};
    bool default_clip_enabled_{false};
    SDL_Rect default_clip_rect_{0, 0, 0, 0};

    std::vector<Vertex> batch_;
    SDL_GPUTexture* batch_tex_{nullptr};
    BlendMode batch_blend_{BlendMode::None};
    ScaleMode batch_scale_{ScaleMode::Nearest};

    int32_t swap_interval_{1};
    bool present_sync_{false};
    bool opaque_backbuffer_alpha_{false};
    std::string last_error_;
};

}  // namespace ants::app
