#pragma once

// Dual-backend 2D rendering abstraction:
//   - Sdl2dBackend: wraps SDL_Renderer directly (preserves 100% existing behavior for --headless, SDL_VIDEO_DRIVER=dummy,
//     all existing pixel-parity tests, and automatic fallback when OpenGL is unavailable).
//   - Gl2dBackend: OpenGL 3.3 Core (desktop) / WebGL2 GLES 3.0 (Emscripten) batched 2D renderer sharing the window's GL
//     context, cleanly separating window points (SDL_GetWindowSize) from HiDPI backing pixels (SDL_GL_GetDrawableSize).

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL.h>

namespace ants::app {

enum class BackendKind : uint8_t {
    Sdl2d,
    Gl2d,
    Gpu2d
};

enum class BlendMode : uint8_t {
    None,   // dst = src (SDL_BLENDMODE_NONE)
    Blend,  // straight alpha src*a + dst*(1-a), dstA = srcA + dstA*(1-srcA) (SDL_BLENDMODE_BLEND)
    Add     // additive bloom src*a + dst, dstA = dstA (SDL_BLENDMODE_ADD)
};

enum class ScaleMode : uint8_t {
    Nearest,
    Linear
};

enum class TextureAccess : uint8_t {
    Static,
    Streaming,
    Target
};

/// Opaque handle to a 2D texture owned by an IRenderBackend2D. Zero represents an invalid / null texture.
struct TextureHandle {
    uint64_t id{0};
    constexpr explicit operator bool() const noexcept { return id != 0; }
    constexpr bool operator==(const TextureHandle& o) const noexcept { return id == o.id; }
    constexpr bool operator!=(const TextureHandle& o) const noexcept { return id != o.id; }
};

struct Color4u8 {
    uint8_t r{255};
    uint8_t g{255};
    uint8_t b{255};
    uint8_t a{255};
};

/// Pure desktop presentation / frame-pacing decisions (unit-testable without a live GL context).
struct FramePacingPolicy {
    static constexpr int32_t kDefaultRefreshHz = 60;
    static constexpr int32_t kMinFallbackRefreshHz = 30;
    static constexpr int32_t kMaxFallbackRefreshHz = 240;

    /// OpenGL swap interval requested for desktop presentation:
    /// Always requests standard tear-free VSync (1) instead of adaptive late-swap tearing (-1,
    /// WGL_EXT_swap_control_tear / GLX_EXT_swap_control_tear), which tears mid-scanout whenever
    /// a 3D frame misses vblank during vertical panning or on high-refresh displays.
    static constexpr int32_t desired_swap_interval(int32_t /*fps_limit*/) noexcept {
        return 1;
    }

    /// Opt-in variant (--adaptive-vsync or ANTS_ADAPTIVE_VSYNC=1): requests adaptive late-swap (-1) so a frame that
    /// just misses vblank is shown at once (about 45 FPS) instead of waiting a whole refresh (30 FPS), at the price of an
    /// occasional tear on those frames. Callers must fall back to 1 when the driver rejects -1.
    static constexpr int32_t desired_swap_interval(int32_t fps_limit, bool adaptive) noexcept {
        return adaptive ? -1 : desired_swap_interval(fps_limit);
    }

    /// True when the active OpenGL swap interval guarantees vblank-synchronized, tear-free presentation.
    /// Both 0 (immediate) and negative values (-1 adaptive late-swap tearing) permit screen tearing.
    static constexpr bool swap_interval_is_tear_free(int32_t active_interval) noexcept {
        return active_interval > 0;
    }

    /// Effective software FPS cap used by Application::run() on desktop:
    /// - Explicit user cap (fps_limit > 0): pace strictly to fps_limit.
    /// - Unlimited (fps_limit <= 0) with active tear-free VSync: return 0 (no double-throttling;
    ///   VSync paces swaps smoothly at the display's native refresh rate).
    /// - Unlimited (fps_limit <= 0) when VSync is unavailable/inactive (active_interval <= 0):
    ///   fall back to pacing at the display's refresh rate (clamped to [30, 240], default 60 Hz)
    ///   to prevent uncapped GPU queue saturation and screen tearing.
    static constexpr int32_t effective_software_fps_cap(int32_t fps_limit,
                                                        bool vsync_active,
                                                        int32_t display_refresh_hz) noexcept {
        if (fps_limit > 0) return fps_limit;
        if (vsync_active) return 0;
        if (display_refresh_hz <= 0) return kDefaultRefreshHz;
        if (display_refresh_hz < kMinFallbackRefreshHz) return kMinFallbackRefreshHz;
        if (display_refresh_hz > kMaxFallbackRefreshHz) return kMaxFallbackRefreshHz;
        return display_refresh_hz;
    }
};

class IRenderBackend2D {
public:
    virtual ~IRenderBackend2D() = default;

    virtual BackendKind kind() const noexcept = 0;
    virtual bool is_software() const noexcept = 0;
    virtual bool supports_render_targets() const noexcept = 0;
    virtual int32_t max_texture_width() const noexcept = 0;
    virtual int32_t max_texture_height() const noexcept = 0;
    virtual SDL_Renderer* sdl_renderer() const noexcept { return nullptr; }
    virtual SDL_GLContext gl_context() const noexcept { return nullptr; }
    virtual SDL_GPUDevice* gpu_device() const noexcept { return nullptr; }
    virtual const std::string& last_error() const noexcept = 0;

    /// True when the backend installs an event watch that turns the mouse/touch events' window coordinates into the canvas's (Sdl2dBackend: SDL2's
    /// renderer had it built in; SDL3's has none, so Sdl2dBackend adds the same one); false when the application must transform raw SDL_PollEvent
    /// mouse/touch coordinates via window_to_logical() (Gl2dBackend).
    virtual bool handles_event_scaling() const noexcept = 0;

    // Logical canvas & coordinate conversions (points vs Retina backing pixels)
    virtual void set_logical_size(int32_t w, int32_t h) = 0;
    virtual void get_logical_size(int32_t& w, int32_t& h) const noexcept = 0;
    /// Backing framebuffer output size in device pixels (sdl::render_output_size / SDL_GetWindowSizeInPixels).
    virtual void get_output_size(int32_t& out_w, int32_t& out_h) const noexcept = 0;
    /// Window size in points (SDL_GetWindowSize).
    virtual void get_window_size(int32_t& win_w, int32_t& win_h) const noexcept = 0;
    /// Converts window-point coordinates to logical canvas coordinates (or backing pixels when logical size is 0).
    virtual void window_to_logical(float win_x, float win_y, float& log_x, float& log_y) const noexcept = 0;
    /// Converts logical canvas coordinates back to window-point coordinates.
    virtual void logical_to_window(float log_x, float log_y, int32_t& win_x, int32_t& win_y) const noexcept = 0;

    // Textures (RGBA8 top-down pixel order: SDL_PIXELFORMAT_RGBA32)
    virtual TextureHandle create_texture_rgba(int32_t w, int32_t h, TextureAccess access,
                                              const uint8_t* rgba_pixels = nullptr, int32_t pitch = 0) = 0;
    virtual TextureHandle create_texture_from_surface(SDL_Surface* surface) = 0;
    virtual void destroy_texture(TextureHandle tex) = 0;
    virtual bool update_texture_rgba(TextureHandle tex, const uint8_t* rgba_pixels, int32_t pitch) = 0;
    virtual void set_texture_blend_mode(TextureHandle tex, BlendMode mode) = 0;
    virtual void set_texture_scale_mode(TextureHandle tex, ScaleMode mode) = 0;
    /// Enables or disables hardware mipmaps (`GL_LINEAR_MIPMAP_LINEAR` min filter under `ScaleMode::Linear`) on static textures.
    virtual void set_texture_mipmaps(TextureHandle tex, bool enabled) { (void)tex; (void)enabled; }
    virtual void set_texture_color_mod(TextureHandle tex, uint8_t r, uint8_t g, uint8_t b) = 0;
    virtual void set_texture_alpha_mod(TextureHandle tex, uint8_t a) = 0;

    // Render targets & clipping
    virtual bool set_render_target(TextureHandle target) = 0;
    virtual TextureHandle get_render_target() const noexcept = 0;
    virtual void set_clip_rect(const SDL_Rect* rect) = 0;
    virtual bool is_clip_enabled() const noexcept = 0;
    virtual SDL_Rect get_clip_rect() const noexcept = 0;

    // Primitives, blits, readback & present
    virtual void clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) = 0;
    // Fractional translation for world-attached HUD geometry on the 3D (GL) backend.
    virtual void fill_rect_offset(const SDL_Rect& rect, float, float, Color4u8 color, BlendMode blend) {
        fill_rect(rect, color, blend);
    }
    virtual void fill_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) = 0;
    virtual void draw_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) = 0;
    virtual void draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, Color4u8 color, BlendMode blend) = 0;
    virtual void draw_point(int32_t x, int32_t y, Color4u8 color, BlendMode blend) = 0;
    virtual void copy(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst) = 0;
    virtual void copy_f(TextureHandle tex, const SDL_Rect* src, const SDL_FRect* dst) = 0;
    /// Reads RGBA8 pixels (top-down) from the active render target (default backbuffer or bound target).
    virtual bool read_pixels_rgba(const SDL_Rect* area, uint8_t* out_rgba, int32_t pitch) = 0;
    /// Flushes any queued 2D draw batches before raw OpenGL 3D passes interleave on the shared context.
    virtual void flush_batch() {}
    /// Requests a synchronous GPU flush on the next present() so DWM / OS screenshot tools capture a fresh frame.
    virtual void set_present_sync(bool sync) { (void)sync; }
    virtual void set_opaque_backbuffer_alpha(bool opaque) noexcept { (void)opaque; }
    virtual bool opaque_backbuffer_alpha() const noexcept { return false; }
    /// Sets the OpenGL swap interval (1 = tear-free VSync, 0 = immediate). Returns true on success.
    virtual bool set_swap_interval(int32_t interval) { (void)interval; return false; }
    /// Returns the active swap interval (1+ = tear-free VSync, 0 = immediate/unavailable, -1 = adaptive tear).
    virtual int32_t swap_interval() const noexcept { return 0; }
    virtual void present() = 0;
};

class Sdl2dBackend final : public IRenderBackend2D {
public:
    Sdl2dBackend() = default;
    ~Sdl2dBackend() override;

    Sdl2dBackend(const Sdl2dBackend&) = delete;
    Sdl2dBackend& operator=(const Sdl2dBackend&) = delete;

    bool init(SDL_Window* window);
    void shutdown();

    BackendKind kind() const noexcept override { return BackendKind::Sdl2d; }
    bool is_software() const noexcept override { return software_; }
    bool supports_render_targets() const noexcept override;
    int32_t max_texture_width() const noexcept override { return max_tex_w_; }
    int32_t max_texture_height() const noexcept override { return max_tex_h_; }
    SDL_Renderer* sdl_renderer() const noexcept override { return renderer_; }
    const std::string& last_error() const noexcept override { return last_error_; }
    bool handles_event_scaling() const noexcept override { return true; }    // (its event watch: init)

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
    TextureHandle get_render_target() const noexcept override;
    void set_clip_rect(const SDL_Rect* rect) override;
    bool is_clip_enabled() const noexcept override;
    SDL_Rect get_clip_rect() const noexcept override;

    void clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) override;
    void fill_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) override;
    void draw_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) override;
    void draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, Color4u8 color, BlendMode blend) override;
    void draw_point(int32_t x, int32_t y, Color4u8 color, BlendMode blend) override;
    void copy(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst) override;
    void copy_f(TextureHandle tex, const SDL_Rect* src, const SDL_FRect* dst) override;
    bool read_pixels_rgba(const SDL_Rect* area, uint8_t* out_rgba, int32_t pitch) override;
    int32_t swap_interval() const noexcept override { return vsync_active_ ? 1 : 0; }
    void present() override;

private:
    static SDL_Texture* unpack(TextureHandle h) noexcept;
    static TextureHandle pack(SDL_Texture* t) noexcept;

    SDL_Window* window_{nullptr};
    SDL_Renderer* renderer_{nullptr};
    bool software_{false};
    bool vsync_active_{false};
    int32_t max_tex_w_{0};
    int32_t max_tex_h_{0};
    std::string last_error_;
};

class Gl2dBackend final : public IRenderBackend2D {
public:
    Gl2dBackend() = default;
    ~Gl2dBackend() override;

    Gl2dBackend(const Gl2dBackend&) = delete;
    Gl2dBackend& operator=(const Gl2dBackend&) = delete;

    /// Sets SDL_GL attributes for OpenGL 3.3 Core (desktop) or ES 3.0 / WebGL2 (Emscripten).
    /// Must be called before SDL_CreateWindow(..., SDL_WINDOW_OPENGL | ...).
    static void configure_gl_attributes() noexcept;

    /// Pure coordinate conversions exposed for headless unit testing (separating window points from HiDPI backing pixels).
    static void map_window_to_logical(float win_x, float win_y,
                                      int32_t win_w, int32_t win_h,
                                      int32_t out_w, int32_t out_h,
                                      int32_t logical_w, int32_t logical_h,
                                      float& log_x, float& log_y) noexcept;
    static void map_logical_to_window(float log_x, float log_y,
                                      int32_t win_w, int32_t win_h,
                                      int32_t out_w, int32_t out_h,
                                      int32_t logical_w, int32_t logical_h,
                                      int32_t& win_x, int32_t& win_y) noexcept;

    bool init(SDL_Window* window);
    void shutdown();

    BackendKind kind() const noexcept override { return BackendKind::Gl2d; }
    bool is_software() const noexcept override { return false; }
    bool supports_render_targets() const noexcept override { return gl_ctx_ != nullptr; }
    int32_t max_texture_width() const noexcept override { return max_tex_size_; }
    int32_t max_texture_height() const noexcept override { return max_tex_size_; }
    SDL_GLContext gl_context() const noexcept override { return gl_ctx_; }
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
    void set_texture_mipmaps(TextureHandle tex, bool enabled) override;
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
    void set_present_sync(bool sync) override { present_sync_ = sync; }
    void set_opaque_backbuffer_alpha(bool opaque) noexcept override { opaque_backbuffer_alpha_ = opaque; }
    bool opaque_backbuffer_alpha() const noexcept override { return opaque_backbuffer_alpha_; }
    void enforce_opaque_default_backbuffer_alpha();
    bool set_swap_interval(int32_t interval) override;
    int32_t swap_interval() const noexcept override;
    void flush_batch() override { flush(); }
    void present() override;

private:
    struct GlTexture {
        uint32_t gl_tex{0};
        uint32_t gl_fbo{0};
        int32_t w{0};
        int32_t h{0};
        BlendMode blend{BlendMode::None};
        ScaleMode scale{ScaleMode::Nearest};
        bool mipmaps{false};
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

    bool compile_shaders();
    void apply_viewport_and_scissor(int32_t& proj_w, int32_t& proj_h, float& flip_y) const;
    void push_quad(uint32_t gl_tex, BlendMode blend, ScaleMode scale,
                   float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1,
                   Color4u8 color);
    void flush();
    GlTexture* find_texture(TextureHandle h) noexcept;
    const GlTexture* find_texture(TextureHandle h) const noexcept;
    uint32_t active_fbo() const noexcept;

    SDL_Window* window_{nullptr};
    SDL_GLContext gl_ctx_{nullptr};
    int32_t max_tex_size_{4096};
    int32_t logical_w_{0};
    int32_t logical_h_{0};

    uint32_t program_{0};
    uint32_t vao_{0};
    uint32_t vbo_{0};
    size_t vbo_cap_bytes_{0u};
    uint32_t white_tex_{0};
    int32_t u_proj_size_{-1};
    int32_t u_flip_y_{-1};
    int32_t u_tex_{-1};

    uint64_t next_id_{1};
    std::unordered_map<uint64_t, GlTexture> textures_;
    TextureHandle current_target_{0};
    bool default_clip_enabled_{false};
    SDL_Rect default_clip_rect_{0, 0, 0, 0};

    std::vector<Vertex> batch_;
    uint32_t batch_tex_{0};
    BlendMode batch_blend_{BlendMode::None};
    ScaleMode batch_scale_{ScaleMode::Nearest};
    bool present_sync_{false};
    bool opaque_backbuffer_alpha_{false};
    std::string last_error_;
};

}  // namespace ants::app
