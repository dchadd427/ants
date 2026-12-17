// Gl2dBackend: OpenGL 3.3 Core (desktop) / WebGL2 GLES 3.0 (Emscripten) 2D rendering backend.
// Uses unified GLSL 330 core / 300 es shaders, batched quads (1-px lines, points, and rect outlines rasterized as quads
// for cross-GPU pixel parity), FBO offscreen render targets with top-down memory layout, and strict separation of
// window points (SDL_GetWindowSize) from HiDPI backing pixels (SDL_GL_GetDrawableSize).

#include "ants_app/render_backend.hpp"
#include "ants_app/canvas_layout.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/win32_dwm_present.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#if defined(__EMSCRIPTEN__)
#include <emscripten/html5.h>
#include <unordered_map>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#if defined(__has_include) && __has_include(<SDL_syswm.h>)
#include <SDL_syswm.h>
#else
#include <SDL2/SDL_syswm.h>
#endif
#endif

namespace ants::app {

namespace {

constexpr size_t kMaxBatchQuads = 4096;
constexpr size_t kMaxBatchVerts = kMaxBatchQuads * 6;
#if defined(__EMSCRIPTEN__)
constexpr size_t kWebRingVerts = kMaxBatchVerts * 2u;
std::unordered_map<uint32_t, size_t> g_vbo_ring_vert;
#endif

#if defined(__EMSCRIPTEN__)
  #define ANTS_GLSL_VERT_HEADER "#version 300 es\nprecision highp float;\n"
  #define ANTS_GLSL_FRAG_HEADER "#version 300 es\nprecision highp float;\nprecision highp sampler2D;\n"
#else
  #define ANTS_GLSL_VERT_HEADER "#version 330 core\n"
  #define ANTS_GLSL_FRAG_HEADER "#version 330 core\n"
#endif

constexpr const char* kVertShaderSrc = ANTS_GLSL_VERT_HEADER R"(
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;
uniform vec2 u_proj_size;
uniform float u_flip_y;
out vec2 v_uv;
out vec4 v_color;
void main() {
    float nx = (a_pos.x / u_proj_size.x) * 2.0 - 1.0;
    float ny = u_flip_y * (1.0 - (a_pos.y / u_proj_size.y) * 2.0);
    gl_Position = vec4(nx, ny, 0.0, 1.0);
    v_uv = a_uv;
    v_color = a_color;
}
)";

constexpr const char* kFragShaderSrc = ANTS_GLSL_FRAG_HEADER R"(
in vec2 v_uv;
in vec4 v_color;
uniform sampler2D u_tex;
out vec4 o_color;
void main() {
    o_color = texture(u_tex, v_uv) * v_color;
}
)";

uint32_t compile_stage(gl::GLenum type, const char* src, std::string& error_out) {
    const uint32_t shader = gl::create_shader(type);
    if (shader == 0) {
        error_out = "glCreateShader returned 0";
        return 0;
    }
    gl::shader_source(shader, 1, &src, nullptr);
    gl::compile_shader(shader);
    gl::GLint status = 0;
    gl::get_shader_iv(shader, gl::kCompileStatus, &status);
    if (status == 0) {
        gl::GLint log_len = 0;
        gl::get_shader_iv(shader, gl::kInfoLogLength, &log_len);
        std::string log(static_cast<size_t>(std::max<gl::GLint>(1, log_len)), '\0');
        gl::GLsizei written = 0;
        gl::get_shader_info_log(shader, static_cast<gl::GLsizei>(log.size()), &written, log.data());
        log.resize(static_cast<size_t>(std::max<gl::GLsizei>(0, written)));
        error_out = "shader compile failed: " + log;
        gl::delete_shader(shader);
        return 0;
    }
    return shader;
}

gl::GLint gl_filter(ScaleMode mode) noexcept {
    return mode == ScaleMode::Linear ? static_cast<gl::GLint>(gl::kLinear) : static_cast<gl::GLint>(gl::kNearest);
}

gl::GLint gl_min_filter(ScaleMode mode, bool mipmaps) noexcept {
    if (mode == ScaleMode::Linear) {
        return mipmaps ? static_cast<gl::GLint>(gl::kLinearMipmapLinear)
                       : static_cast<gl::GLint>(gl::kLinear);
    }
    return static_cast<gl::GLint>(gl::kNearest);
}

std::vector<uint8_t> pack_tight_rgba(const uint8_t* src, int32_t w, int32_t h, int32_t pitch) {
    const size_t row_bytes = static_cast<size_t>(w) * 4u;
    std::vector<uint8_t> packed(row_bytes * static_cast<size_t>(h));
    for (int32_t y = 0; y < h; ++y) {
        std::memcpy(packed.data() + static_cast<size_t>(y) * row_bytes,
                    src + static_cast<size_t>(y) * static_cast<size_t>(pitch),
                    row_bytes);
    }
    return packed;
}

}  // namespace

void Gl2dBackend::configure_gl_attributes() noexcept {
#if defined(__EMSCRIPTEN__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  #if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
  #endif
#endif
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
#if defined(__EMSCRIPTEN__)
    // Keep the WebGL2 canvas opaque (no alpha compositing overhead); MSAA is controlled by JS
    // WebGL2 context attributes (`antialias` in player_boot.js per GPU tier).
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
#endif
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
}

void Gl2dBackend::map_window_to_logical(float win_x, float win_y,
                                        int32_t win_w, int32_t win_h,
                                        int32_t out_w, int32_t out_h,
                                        int32_t logical_w, int32_t logical_h,
                                        float& log_x, float& log_y) noexcept {
    if (out_w <= 0 || out_h <= 0) { out_w = win_w; out_h = win_h; }
    const double dpi_x = (win_w > 0 && out_w > 0) ? (static_cast<double>(out_w) / static_cast<double>(win_w)) : 1.0;
    const double dpi_y = (win_h > 0 && out_h > 0) ? (static_cast<double>(out_h) / static_cast<double>(win_h)) : 1.0;
    const double rx = static_cast<double>(win_x) * dpi_x;
    const double ry = static_cast<double>(win_y) * dpi_y;
    if (logical_w <= 0 || logical_h <= 0 || out_w <= 0 || out_h <= 0) {
        log_x = static_cast<float>(rx); log_y = static_cast<float>(ry); return;
    }
    const CanvasFit fit = CanvasLayout{logical_w, logical_h}.fit(out_w, out_h);
    if (fit.scale <= 0.0) { log_x = win_x; log_y = win_y; return; }
    log_x = static_cast<float>((rx - static_cast<double>(fit.viewport.x)) / fit.scale);
    log_y = static_cast<float>((ry - static_cast<double>(fit.viewport.y)) / fit.scale);
}

void Gl2dBackend::map_logical_to_window(float log_x, float log_y,
                                        int32_t win_w, int32_t win_h,
                                        int32_t out_w, int32_t out_h,
                                        int32_t logical_w, int32_t logical_h,
                                        int32_t& win_x, int32_t& win_y) noexcept {
    if (out_w <= 0 || out_h <= 0) { out_w = win_w; out_h = win_h; }
    const double dpi_x = (win_w > 0 && out_w > 0) ? (static_cast<double>(out_w) / static_cast<double>(win_w)) : 1.0;
    const double dpi_y = (win_h > 0 && out_h > 0) ? (static_cast<double>(out_h) / static_cast<double>(win_h)) : 1.0;
    if (logical_w <= 0 || logical_h <= 0 || out_w <= 0 || out_h <= 0) {
        win_x = static_cast<int32_t>(std::floor(static_cast<double>(log_x) / dpi_x));
        win_y = static_cast<int32_t>(std::floor(static_cast<double>(log_y) / dpi_y));
        return;
    }
    const CanvasFit fit = CanvasLayout{logical_w, logical_h}.fit(out_w, out_h);
    if (fit.scale <= 0.0) { win_x = static_cast<int32_t>(std::floor(log_x)); win_y = static_cast<int32_t>(std::floor(log_y)); return; }
    const double rx = static_cast<double>(log_x) * fit.scale + static_cast<double>(fit.viewport.x);
    const double ry = static_cast<double>(log_y) * fit.scale + static_cast<double>(fit.viewport.y);
    win_x = static_cast<int32_t>(std::floor(rx / dpi_x));
    win_y = static_cast<int32_t>(std::floor(ry / dpi_y));
}

Gl2dBackend::~Gl2dBackend() {
    shutdown();
}

bool Gl2dBackend::compile_shaders() {
    const uint32_t vs = compile_stage(gl::kVertexShader, kVertShaderSrc, last_error_);
    if (vs == 0) return false;
    const uint32_t fs = compile_stage(gl::kFragmentShader, kFragShaderSrc, last_error_);
    if (fs == 0) {
        gl::delete_shader(vs);
        return false;
    }
    program_ = gl::create_program();
    if (program_ == 0) {
        gl::delete_shader(vs);
        gl::delete_shader(fs);
        last_error_ = "glCreateProgram returned 0";
        return false;
    }
    gl::attach_shader(program_, vs);
    gl::attach_shader(program_, fs);
    gl::link_program(program_);
    gl::delete_shader(vs);
    gl::delete_shader(fs);

    gl::GLint linked = 0;
    gl::get_program_iv(program_, gl::kLinkStatus, &linked);
    if (linked == 0) {
        gl::GLint log_len = 0;
        gl::get_program_iv(program_, gl::kInfoLogLength, &log_len);
        std::string log(static_cast<size_t>(std::max<gl::GLint>(1, log_len)), '\0');
        gl::GLsizei written = 0;
        gl::get_program_info_log(program_, static_cast<gl::GLsizei>(log.size()), &written, log.data());
        log.resize(static_cast<size_t>(std::max<gl::GLsizei>(0, written)));
        last_error_ = "program link failed: " + log;
        gl::delete_program(program_);
        program_ = 0;
        return false;
    }

    u_proj_size_ = gl::get_uniform_location(program_, "u_proj_size");
    u_flip_y_ = gl::get_uniform_location(program_, "u_flip_y");
    u_tex_ = gl::get_uniform_location(program_, "u_tex");
    gl::use_program(program_);
    gl::uniform_1i(u_tex_, 0);
    return true;
}

bool Gl2dBackend::init(SDL_Window* window) {
    shutdown();
    window_ = window;
    last_error_.clear();
    if (window_ == nullptr) {
        last_error_ = "window is null";
        return false;
    }
    if ((SDL_GetWindowFlags(window_) & SDL_WINDOW_OPENGL) == 0) {
        last_error_ = "window was not created with SDL_WINDOW_OPENGL";
        window_ = nullptr;
        return false;
    }

    gl_ctx_ = SDL_GL_CreateContext(window_);
    if (gl_ctx_ == nullptr) {
        last_error_ = std::string("SDL_GL_CreateContext failed: ") + SDL_GetError();
        window_ = nullptr;
        return false;
    }
    if (SDL_GL_MakeCurrent(window_, gl_ctx_) != 0) {
        last_error_ = std::string("SDL_GL_MakeCurrent failed: ") + SDL_GetError();
        shutdown();
        return false;
    }
    // Standard tear-free VSync (1): avoid adaptive late-swap tearing (-1 / WGL_EXT_swap_control_tear),
    // which swaps mid-scanout whenever a 3D frame misses vblank during vertical panning.
    set_swap_interval(FramePacingPolicy::desired_swap_interval(0));

    std::string missing;
    if (!gl::load(&missing)) {
        last_error_ = "missing OpenGL 3.3 Core entry points: " + missing;
        shutdown();
        return false;
    }

    gl::GLint max_tex = 0;
    gl::get_integerv(gl::kMaxTextureSize, &max_tex);
    max_tex_size_ = max_tex > 0 ? static_cast<int32_t>(max_tex) : 4096;

    if (!compile_shaders()) {
        shutdown();
        return false;
    }

    gl::gen_vertex_arrays(1, &vao_);
    gl::gen_buffers(1, &vbo_);
    gl::bind_vertex_array(vao_);
    gl::bind_buffer(gl::kArrayBuffer, vbo_);
#if defined(__EMSCRIPTEN__)
    vbo_cap_bytes_ = kWebRingVerts * sizeof(Vertex);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(vbo_cap_bytes_), nullptr, gl::kStreamDraw);
    g_vbo_ring_vert[vbo_] = 0u;
#else
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(kMaxBatchVerts * sizeof(Vertex)), nullptr, gl::kStreamDraw);
#endif

    const gl::GLsizei stride = static_cast<gl::GLsizei>(sizeof(Vertex));
    gl::enable_vertex_attrib_array(0);
    gl::vertex_attrib_pointer(0, 2, gl::kFloat, gl::kFalse, stride, reinterpret_cast<const void*>(offsetof(Vertex, x)));
    gl::enable_vertex_attrib_array(1);
    gl::vertex_attrib_pointer(1, 2, gl::kFloat, gl::kFalse, stride, reinterpret_cast<const void*>(offsetof(Vertex, u)));
    gl::enable_vertex_attrib_array(2);
    gl::vertex_attrib_pointer(2, 4, gl::kFloat, gl::kFalse, stride, reinterpret_cast<const void*>(offsetof(Vertex, r)));
    gl::bind_vertex_array(0);

    // 1x1 opaque white texture used by solid quad draws (rects, outlines, lines, points)
    const uint8_t white[4] = {255, 255, 255, 255};
    gl::gen_textures(1, &white_tex_);
    gl::bind_texture(gl::kTexture2D, white_tex_);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), 1, 1, 0, gl::kRgba, gl::kUnsignedByte, white);
    gl::bind_texture(gl::kTexture2D, 0);

    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::disable(gl::kDepthTest);
    gl::disable(gl::kCullFace);
    batch_.reserve(1024);
    return true;
}

void Gl2dBackend::shutdown() {
    batch_.clear();
    if (gl_ctx_ != nullptr && window_ != nullptr) {
        SDL_GL_MakeCurrent(window_, gl_ctx_);
        if (gl::loaded()) {
            gl::bind_framebuffer(gl::kFramebuffer, 0);
            for (auto& pair : textures_) {
                if (pair.second.gl_fbo != 0) gl::delete_framebuffers(1, &pair.second.gl_fbo);
                if (pair.second.gl_tex != 0) gl::delete_textures(1, &pair.second.gl_tex);
            }
            if (white_tex_ != 0) gl::delete_textures(1, &white_tex_);
            if (vbo_ != 0) gl::delete_buffers(1, &vbo_);
            if (vao_ != 0) gl::delete_vertex_arrays(1, &vao_);
            if (program_ != 0) gl::delete_program(program_);
        }
        SDL_GL_DeleteContext(gl_ctx_);
    }
    textures_.clear();
#if defined(__EMSCRIPTEN__)
    if (vbo_ != 0) g_vbo_ring_vert.erase(vbo_);
#endif
    gl_ctx_ = nullptr;
    window_ = nullptr;
    white_tex_ = vbo_ = vao_ = program_ = 0;
    vbo_cap_bytes_ = 0u;
    u_proj_size_ = u_flip_y_ = u_tex_ = -1;
    current_target_ = TextureHandle{0};
    present_sync_ = false;
    opaque_backbuffer_alpha_ = false;
    default_clip_enabled_ = false;
    default_clip_rect_ = SDL_Rect{0, 0, 0, 0};
    logical_w_ = logical_h_ = 0;
}

Gl2dBackend::GlTexture* Gl2dBackend::find_texture(TextureHandle h) noexcept {
    if (!h) return nullptr;
    auto it = textures_.find(h.id);
    return it == textures_.end() ? nullptr : &it->second;
}

const Gl2dBackend::GlTexture* Gl2dBackend::find_texture(TextureHandle h) const noexcept {
    if (!h) return nullptr;
    auto it = textures_.find(h.id);
    return it == textures_.end() ? nullptr : &it->second;
}

uint32_t Gl2dBackend::active_fbo() const noexcept {
    const GlTexture* target = find_texture(current_target_);
    return target != nullptr ? target->gl_fbo : 0u;
}

void Gl2dBackend::set_logical_size(int32_t w, int32_t h) {
    flush();
    logical_w_ = w > 0 ? w : 0;
    logical_h_ = h > 0 ? h : 0;
}

void Gl2dBackend::get_logical_size(int32_t& w, int32_t& h) const noexcept {
    w = logical_w_;
    h = logical_h_;
}

void Gl2dBackend::get_output_size(int32_t& out_w, int32_t& out_h) const noexcept {
    out_w = 0;
    out_h = 0;
    if (window_ == nullptr) return;
#if defined(__EMSCRIPTEN__)
    int cw = 0;
    int ch = 0;
    if (emscripten_get_canvas_element_size("#canvas", &cw, &ch) == EMSCRIPTEN_RESULT_SUCCESS &&
        cw > 0 && ch > 0) {
        out_w = static_cast<int32_t>(cw);
        out_h = static_cast<int32_t>(ch);
        return;
    }
#endif
    SDL_GL_GetDrawableSize(window_, &out_w, &out_h);
    if (out_w <= 0 || out_h <= 0) SDL_GetWindowSize(window_, &out_w, &out_h);
}

void Gl2dBackend::get_window_size(int32_t& win_w, int32_t& win_h) const noexcept {
    win_w = 0;
    win_h = 0;
    if (window_ == nullptr) return;
    SDL_GetWindowSize(window_, &win_w, &win_h);
}

void Gl2dBackend::window_to_logical(float win_x, float win_y, float& log_x, float& log_y) const noexcept {
    int32_t win_w = 0, win_h = 0, out_w = 0, out_h = 0;
    get_window_size(win_w, win_h);
    get_output_size(out_w, out_h);
    map_window_to_logical(win_x, win_y, win_w, win_h, out_w, out_h, logical_w_, logical_h_, log_x, log_y);
}

void Gl2dBackend::logical_to_window(float log_x, float log_y, int32_t& win_x, int32_t& win_y) const noexcept {
    int32_t win_w = 0, win_h = 0, out_w = 0, out_h = 0;
    get_window_size(win_w, win_h);
    get_output_size(out_w, out_h);
    map_logical_to_window(log_x, log_y, win_w, win_h, out_w, out_h, logical_w_, logical_h_, win_x, win_y);
}

TextureHandle Gl2dBackend::create_texture_rgba(int32_t w, int32_t h, TextureAccess access,
                                               const uint8_t* rgba_pixels, int32_t pitch) {
    if (gl_ctx_ == nullptr || w <= 0 || h <= 0 || w > max_tex_size_ || h > max_tex_size_) {
        last_error_ = "invalid texture dimensions or inactive GL context";
        return TextureHandle{0};
    }

    GlTexture tex{};
    tex.w = w;
    tex.h = h;
    gl::gen_textures(1, &tex.gl_tex);
    if (tex.gl_tex == 0) {
        last_error_ = "glGenTextures failed";
        return TextureHandle{0};
    }

    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, tex.gl_tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, gl_filter(tex.scale));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, gl_filter(tex.scale));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));

    std::vector<uint8_t> packed;
    const void* upload_ptr = rgba_pixels;
    if (rgba_pixels != nullptr && pitch > 0 && pitch != w * 4) {
        packed = pack_tight_rgba(rgba_pixels, w, h, pitch);
        upload_ptr = packed.data();
    }
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), w, h, 0, gl::kRgba, gl::kUnsignedByte, upload_ptr);
    gl::bind_texture(gl::kTexture2D, 0);

    if (access == TextureAccess::Target) {
        gl::gen_framebuffers(1, &tex.gl_fbo);
        gl::bind_framebuffer(gl::kFramebuffer, tex.gl_fbo);
        gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, tex.gl_tex, 0);
        const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
        gl::bind_framebuffer(gl::kFramebuffer, active_fbo());
        if (status != gl::kFramebufferComplete) {
            gl::delete_framebuffers(1, &tex.gl_fbo);
            gl::delete_textures(1, &tex.gl_tex);
            last_error_ = "offscreen framebuffer incomplete";
            return TextureHandle{0};
        }
    }

    const uint64_t id = next_id_++;
    textures_.emplace(id, tex);
    return TextureHandle{id};
}

TextureHandle Gl2dBackend::create_texture_from_surface(SDL_Surface* surface) {
    if (gl_ctx_ == nullptr || surface == nullptr || surface->w <= 0 || surface->h <= 0) return TextureHandle{0};
    SDL_Surface* src = surface;
    SDL_Surface* converted = nullptr;
    if (surface->format->format != SDL_PIXELFORMAT_RGBA32) {
        converted = SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_RGBA32, 0);
        if (converted == nullptr) {
            last_error_ = SDL_GetError();
            return TextureHandle{0};
        }
        src = converted;
    }

    if (SDL_MUSTLOCK(src)) SDL_LockSurface(src);
    const TextureHandle handle = create_texture_rgba(src->w, src->h, TextureAccess::Static,
                                                     static_cast<const uint8_t*>(src->pixels), src->pitch);
    if (SDL_MUSTLOCK(src)) SDL_UnlockSurface(src);

    SDL_BlendMode sblend = SDL_BLENDMODE_NONE;
    SDL_GetSurfaceBlendMode(surface, &sblend);
    const bool has_alpha = surface->format->Amask != 0 || SDL_HasColorKey(surface) == SDL_TRUE || sblend != SDL_BLENDMODE_NONE;
    if (converted != nullptr) SDL_FreeSurface(converted);

    if (handle && has_alpha) set_texture_blend_mode(handle, BlendMode::Blend);
    return handle;
}

void Gl2dBackend::destroy_texture(TextureHandle tex) {
    auto it = textures_.find(tex.id);
    if (it == textures_.end()) return;
    if (batch_tex_ == it->second.gl_tex) flush();
    if (current_target_ == tex) {
        flush();
        current_target_ = TextureHandle{0};
        if (gl_ctx_ != nullptr) gl::bind_framebuffer(gl::kFramebuffer, 0);
    }
    if (gl_ctx_ != nullptr) {
        if (it->second.gl_fbo != 0) gl::delete_framebuffers(1, &it->second.gl_fbo);
        if (it->second.gl_tex != 0) gl::delete_textures(1, &it->second.gl_tex);
    }
    textures_.erase(it);
}

bool Gl2dBackend::update_texture_rgba(TextureHandle tex, const uint8_t* rgba_pixels, int32_t pitch) {
    GlTexture* t = find_texture(tex);
    if (gl_ctx_ == nullptr || t == nullptr || rgba_pixels == nullptr) return false;
    if (batch_tex_ == t->gl_tex) flush();
    std::vector<uint8_t> packed;
    const void* upload_ptr = rgba_pixels;
    if (pitch > 0 && pitch != t->w * 4) {
        packed = pack_tight_rgba(rgba_pixels, t->w, t->h, pitch);
        upload_ptr = packed.data();
    }
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, t->gl_tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    gl::tex_sub_image_2d(gl::kTexture2D, 0, 0, 0, t->w, t->h, gl::kRgba, gl::kUnsignedByte, upload_ptr);
    if (t->gl_fbo == 0u && t->mipmaps) {
        gl::generate_mipmap(gl::kTexture2D);
    }
    gl::bind_texture(gl::kTexture2D, 0);
    return true;
}

void Gl2dBackend::set_texture_blend_mode(TextureHandle tex, BlendMode mode) {
    if (GlTexture* t = find_texture(tex)) t->blend = mode;
}

void Gl2dBackend::set_texture_scale_mode(TextureHandle tex, ScaleMode mode) {
    if (GlTexture* t = find_texture(tex)) {
        if (t->scale != mode) {
            if (batch_tex_ == t->gl_tex) flush();
            t->scale = mode;
            if (gl_ctx_ != nullptr && t->gl_tex != 0u) {
                gl::active_texture(gl::kTexture0);
                gl::bind_texture(gl::kTexture2D, t->gl_tex);
                gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, gl_min_filter(mode, t->mipmaps));
                gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, gl_filter(mode));
                gl::bind_texture(gl::kTexture2D, 0);
            }
        }
    }
}

void Gl2dBackend::set_texture_mipmaps(TextureHandle tex, bool enabled) {
    GlTexture* t = find_texture(tex);
    if (t == nullptr || t->gl_fbo != 0u) return;
    if (t->mipmaps == enabled) return;
    if (batch_tex_ == t->gl_tex) flush();
    t->mipmaps = enabled;
    if (gl_ctx_ != nullptr && t->gl_tex != 0u) {
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, t->gl_tex);
        if (enabled) {
            gl::generate_mipmap(gl::kTexture2D);
        }
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, gl_min_filter(t->scale, t->mipmaps));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, gl_filter(t->scale));
        gl::bind_texture(gl::kTexture2D, 0);
    }
}

void Gl2dBackend::set_texture_color_mod(TextureHandle tex, uint8_t r, uint8_t g, uint8_t b) {
    if (GlTexture* t = find_texture(tex)) {
        t->r = r;
        t->g = g;
        t->b = b;
    }
}

void Gl2dBackend::set_texture_alpha_mod(TextureHandle tex, uint8_t a) {
    if (GlTexture* t = find_texture(tex)) t->a = a;
}

bool Gl2dBackend::set_render_target(TextureHandle target) {
    if (gl_ctx_ == nullptr) return false;
    if (target == current_target_) return true;
    flush();
    if (!target) {
        current_target_ = TextureHandle{0};
        gl::bind_framebuffer(gl::kFramebuffer, 0);
        return true;
    }
    GlTexture* t = find_texture(target);
    if (t == nullptr || t->gl_fbo == 0) {
        last_error_ = "texture is not a render target";
        return false;
    }
    current_target_ = target;
    gl::bind_framebuffer(gl::kFramebuffer, t->gl_fbo);
    return true;
}

void Gl2dBackend::set_clip_rect(const SDL_Rect* rect) {
    flush();
    if (GlTexture* target = find_texture(current_target_)) {
        if (rect != nullptr) {
            target->clip_enabled = true;
            target->clip_rect = *rect;
        } else {
            target->clip_enabled = false;
            target->clip_rect = SDL_Rect{0, 0, 0, 0};
        }
        return;
    }
    if (rect != nullptr) {
        default_clip_enabled_ = true;
        default_clip_rect_ = *rect;
    } else {
        default_clip_enabled_ = false;
        default_clip_rect_ = SDL_Rect{0, 0, 0, 0};
    }
}

bool Gl2dBackend::is_clip_enabled() const noexcept {
    if (const GlTexture* target = find_texture(current_target_)) return target->clip_enabled;
    return default_clip_enabled_;
}

SDL_Rect Gl2dBackend::get_clip_rect() const noexcept {
    if (const GlTexture* target = find_texture(current_target_)) return target->clip_rect;
    return default_clip_rect_;
}

void Gl2dBackend::apply_viewport_and_scissor(int32_t& proj_w, int32_t& proj_h, float& flip_y) const {
    if (const GlTexture* target = find_texture(current_target_)) {
        // Offscreen FBO uses flipped NDC Y (-1.0) so row 0 is top (same memory orientation as uploaded textures).
        proj_w = target->w;
        proj_h = target->h;
        flip_y = -1.0f;
        gl::viewport(0, 0, target->w, target->h);
        if (target->clip_enabled) {
            const int32_t x0 = std::clamp(target->clip_rect.x, 0, target->w);
            const int32_t y0 = std::clamp(target->clip_rect.y, 0, target->h);
            const int32_t x1 = std::clamp(target->clip_rect.x + std::max(0, target->clip_rect.w), 0, target->w);
            const int32_t y1 = std::clamp(target->clip_rect.y + std::max(0, target->clip_rect.h), 0, target->h);
            gl::enable(gl::kScissorTest);
            gl::scissor(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
        } else {
            gl::disable(gl::kScissorTest);
        }
        return;
    }

    int32_t out_w = 0;
    int32_t out_h = 0;
    get_output_size(out_w, out_h);
    if (out_w <= 0) out_w = 1;
    if (out_h <= 0) out_h = 1;
    flip_y = 1.0f;

    if (logical_w_ > 0 && logical_h_ > 0) {
        proj_w = logical_w_;
        proj_h = logical_h_;
        const CanvasFit fit = CanvasLayout{logical_w_, logical_h_}.fit(out_w, out_h);
        const int32_t vp_gl_y = out_h - (fit.viewport.y + fit.viewport.h);
        gl::viewport(fit.viewport.x, vp_gl_y, fit.viewport.w, fit.viewport.h);
        gl::enable(gl::kScissorTest);
        if (default_clip_enabled_) {
            const int32_t sx0 = fit.viewport.x + static_cast<int32_t>(std::floor(static_cast<double>(default_clip_rect_.x) * fit.scale));
            const int32_t sy0 = fit.viewport.y + static_cast<int32_t>(std::floor(static_cast<double>(default_clip_rect_.y) * fit.scale));
            const int32_t sx1 = fit.viewport.x + static_cast<int32_t>(std::floor(static_cast<double>(default_clip_rect_.x + std::max(0, default_clip_rect_.w)) * fit.scale));
            const int32_t sy1 = fit.viewport.y + static_cast<int32_t>(std::floor(static_cast<double>(default_clip_rect_.y + std::max(0, default_clip_rect_.h)) * fit.scale));
            const int32_t ix0 = std::clamp(sx0, fit.viewport.x, fit.viewport.right());
            const int32_t iy0 = std::clamp(sy0, fit.viewport.y, fit.viewport.bottom());
            const int32_t ix1 = std::clamp(sx1, fit.viewport.x, fit.viewport.right());
            const int32_t iy1 = std::clamp(sy1, fit.viewport.y, fit.viewport.bottom());
            gl::scissor(ix0, out_h - iy1, std::max(0, ix1 - ix0), std::max(0, iy1 - iy0));
        } else {
            gl::scissor(fit.viewport.x, vp_gl_y, fit.viewport.w, fit.viewport.h);
        }
        return;
    }

    // Native backing-pixel mode (logical size == 0, e.g. begin_native())
    proj_w = out_w;
    proj_h = out_h;
    gl::viewport(0, 0, out_w, out_h);
    if (default_clip_enabled_) {
        const int32_t x0 = std::clamp(default_clip_rect_.x, 0, out_w);
        const int32_t y0 = std::clamp(default_clip_rect_.y, 0, out_h);
        const int32_t x1 = std::clamp(default_clip_rect_.x + std::max(0, default_clip_rect_.w), 0, out_w);
        const int32_t y1 = std::clamp(default_clip_rect_.y + std::max(0, default_clip_rect_.h), 0, out_h);
        gl::enable(gl::kScissorTest);
        gl::scissor(x0, out_h - y1, std::max(0, x1 - x0), std::max(0, y1 - y0));
    } else {
        gl::disable(gl::kScissorTest);
    }
}

void Gl2dBackend::flush() {
    if (batch_.empty() || gl_ctx_ == nullptr) return;

    int32_t proj_w = 1;
    int32_t proj_h = 1;
    float flip_y = 1.0f;
    apply_viewport_and_scissor(proj_w, proj_h, flip_y);

    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::disable(gl::kDepthTest);
    gl::disable(gl::kCullFace);
    if (batch_blend_ == BlendMode::Blend) {
        gl::enable(gl::kBlend);
        gl::blend_equation(gl::kFuncAdd);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
    } else if (batch_blend_ == BlendMode::Add) {
        gl::enable(gl::kBlend);
        gl::blend_equation(gl::kFuncAdd);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kZero, gl::kOne);
    } else {
        gl::disable(gl::kBlend);
    }

    gl::use_program(program_);
    gl::uniform_2f(u_proj_size_, static_cast<float>(proj_w), static_cast<float>(proj_h));
    gl::uniform_1f(u_flip_y_, flip_y);

    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, batch_tex_);

    const size_t count = batch_.size();
    const size_t bytes = count * sizeof(Vertex);
    gl::bind_vertex_array(vao_);
    gl::bind_buffer(gl::kArrayBuffer, vbo_);
#if defined(__EMSCRIPTEN__)
    // Ring-buffer uploads across flushes so ANGLE/D3D11 never stalls on repeated offset-0 updates;
    // orphan once only when wrapping or expanding capacity.
    const size_t cap_verts = vbo_cap_bytes_ / sizeof(Vertex);
    size_t& ring_vert = g_vbo_ring_vert[vbo_];
    if (cap_verts < count || ring_vert + count > cap_verts) {
        const size_t next_verts = std::max<size_t>(kWebRingVerts, count * 2u);
        vbo_cap_bytes_ = next_verts * sizeof(Vertex);
        gl::buffer_data(gl::kArrayBuffer,
                        static_cast<gl::GLsizeiptr>(vbo_cap_bytes_),
                        nullptr,
                        gl::kStreamDraw);
        ring_vert = 0u;
    }
    const gl::GLint first_vert = static_cast<gl::GLint>(ring_vert);
    gl::buffer_sub_data(gl::kArrayBuffer,
                        static_cast<gl::GLintptr>(ring_vert * sizeof(Vertex)),
                        static_cast<gl::GLsizeiptr>(bytes),
                        batch_.data());
    ring_vert += count;
    gl::draw_arrays(gl::kTriangles, first_vert, static_cast<gl::GLsizei>(count));
#else
    // Exact-size glBufferData(GL_STREAM_DRAW) orphans the VBO cleanly per batch, avoiding
    // synchronous macOS Metal-GL driver stalls / shadow copies on glBufferSubData.
    gl::buffer_data(gl::kArrayBuffer,
                    static_cast<gl::GLsizeiptr>(bytes),
                    batch_.data(),
                    gl::kStreamDraw);
    gl::draw_arrays(gl::kTriangles, 0, static_cast<gl::GLsizei>(count));
#endif
    gl::bind_vertex_array(0);

    batch_.clear();
}

void Gl2dBackend::push_quad(uint32_t gl_tex, BlendMode blend, ScaleMode scale,
                            float x0, float y0, float x1, float y1,
                            float u0, float v0, float u1, float v1,
                            Color4u8 color) {
    if (gl_ctx_ == nullptr) return;
    // Opaque white-tex quads with alpha=255 produce identical output under BlendMode::Blend, letting solid & translucent UI rects coalesce.
    if (gl_tex == white_tex_ && color.a == 255u && blend == BlendMode::None) {
        blend = BlendMode::Blend;
    }
    if (!batch_.empty() && (batch_tex_ != gl_tex || batch_blend_ != blend || batch_scale_ != scale || batch_.size() + 6 > kMaxBatchVerts)) {
        flush();
    }
    batch_tex_ = gl_tex;
    batch_blend_ = blend;
    batch_scale_ = scale;

    const float cr = static_cast<float>(color.r) / 255.0f;
    const float cg = static_cast<float>(color.g) / 255.0f;
    const float cb = static_cast<float>(color.b) / 255.0f;
    const float ca = static_cast<float>(color.a) / 255.0f;

    batch_.push_back(Vertex{x0, y0, u0, v0, cr, cg, cb, ca});
    batch_.push_back(Vertex{x1, y0, u1, v0, cr, cg, cb, ca});
    batch_.push_back(Vertex{x1, y1, u1, v1, cr, cg, cb, ca});
    batch_.push_back(Vertex{x0, y0, u0, v0, cr, cg, cb, ca});
    batch_.push_back(Vertex{x1, y1, u1, v1, cr, cg, cb, ca});
    batch_.push_back(Vertex{x0, y1, u0, v1, cr, cg, cb, ca});
}

void Gl2dBackend::clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (gl_ctx_ == nullptr) return;
    flush();
    gl::bind_framebuffer(gl::kFramebuffer, active_fbo());
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::disable(gl::kScissorTest);
    gl::clear_color(static_cast<float>(r) / 255.0f,
                    static_cast<float>(g) / 255.0f,
                    static_cast<float>(b) / 255.0f,
                    static_cast<float>(a) / 255.0f);
    if (!current_target_) {
        gl::depth_mask(gl::kTrue);
        gl::clear_depth(1.0f);
        gl::clear(gl::kColorBufferBit | gl::kDepthBufferBit);
    } else {
        gl::clear(gl::kColorBufferBit);
    }
}

void Gl2dBackend::fill_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) {
    fill_rect_offset(rect, 0.0f, 0.0f, color, blend);
}

void Gl2dBackend::fill_rect_offset(const SDL_Rect& rect, float dx, float dy, Color4u8 color, BlendMode blend) {
    if (rect.w <= 0 || rect.h <= 0) return;
    const float x0 = static_cast<float>(rect.x) + dx;
    const float y0 = static_cast<float>(rect.y) + dy;
    push_quad(white_tex_, blend, ScaleMode::Nearest,
              x0, y0, x0 + static_cast<float>(rect.w), y0 + static_cast<float>(rect.h),
              0.0f, 0.0f, 1.0f, 1.0f, color);
}

void Gl2dBackend::draw_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) {
    if (rect.w <= 0 || rect.h <= 0) return;
    if (rect.w == 1 || rect.h == 1) {
        fill_rect(rect, color, blend);
        return;
    }
    // Four non-overlapping 1-px quads: exact cross-GPU pixel parity and no double-blended corners under alpha.
    fill_rect(SDL_Rect{rect.x, rect.y, rect.w, 1}, color, blend);
    fill_rect(SDL_Rect{rect.x, rect.y + rect.h - 1, rect.w, 1}, color, blend);
    if (rect.h > 2) {
        fill_rect(SDL_Rect{rect.x, rect.y + 1, 1, rect.h - 2}, color, blend);
        fill_rect(SDL_Rect{rect.x + rect.w - 1, rect.y + 1, 1, rect.h - 2}, color, blend);
    }
}

void Gl2dBackend::draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, Color4u8 color, BlendMode blend) {
    if (y1 == y2) {
        const int32_t x0 = std::min(x1, x2);
        fill_rect(SDL_Rect{x0, y1, std::abs(x2 - x1) + 1, 1}, color, blend);
        return;
    }
    if (x1 == x2) {
        const int32_t y0 = std::min(y1, y2);
        fill_rect(SDL_Rect{x1, y0, 1, std::abs(y2 - y1) + 1}, color, blend);
        return;
    }
    // Integer Bresenham emitted as 1x1 quads for exact cross-GPU pixel parity
    int32_t x = x1, y = y1;
    const int32_t dx = std::abs(x2 - x1), dy = -std::abs(y2 - y1);
    const int32_t sx = x1 < x2 ? 1 : -1, sy = y1 < y2 ? 1 : -1;
    int32_t err = dx + dy;
    for (;;) {
        draw_point(x, y, color, blend);
        if (x == x2 && y == y2) break;
        const int32_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
    }
}

void Gl2dBackend::draw_point(int32_t x, int32_t y, Color4u8 color, BlendMode blend) { fill_rect(SDL_Rect{x, y, 1, 1}, color, blend); }

void Gl2dBackend::copy(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst) {
    if (dst == nullptr) { copy_f(tex, src, nullptr); return; }
    const SDL_FRect fdst{static_cast<float>(dst->x), static_cast<float>(dst->y), static_cast<float>(dst->w), static_cast<float>(dst->h)};
    copy_f(tex, src, &fdst);
}

void Gl2dBackend::copy_f(TextureHandle tex, const SDL_Rect* src, const SDL_FRect* dst) {
    const GlTexture* t = find_texture(tex);
    if (t == nullptr || t->w <= 0 || t->h <= 0) return;
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    if (src != nullptr) {
        if (src->w <= 0 || src->h <= 0) return;
        const float inv_w = 1.0f / static_cast<float>(t->w);
        const float inv_h = 1.0f / static_cast<float>(t->h);
        u0 = static_cast<float>(src->x) * inv_w;
        v0 = static_cast<float>(src->y) * inv_h;
        u1 = static_cast<float>(src->x + src->w) * inv_w;
        v1 = static_cast<float>(src->y + src->h) * inv_h;
    }

    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    if (dst != nullptr) {
        if (dst->w <= 0.0f || dst->h <= 0.0f) return;
        x0 = dst->x;
        y0 = dst->y;
        x1 = dst->x + dst->w;
        y1 = dst->y + dst->h;
    } else {
        if (const GlTexture* target = find_texture(current_target_)) {
            x1 = static_cast<float>(target->w);
            y1 = static_cast<float>(target->h);
        } else if (logical_w_ > 0 && logical_h_ > 0) {
            x1 = static_cast<float>(logical_w_);
            y1 = static_cast<float>(logical_h_);
        } else {
            int32_t ow = 0;
            int32_t oh = 0;
            get_output_size(ow, oh);
            x1 = static_cast<float>(ow);
            y1 = static_cast<float>(oh);
        }
    }

    push_quad(t->gl_tex, t->blend, t->scale, x0, y0, x1, y1, u0, v0, u1, v1, Color4u8{t->r, t->g, t->b, t->a});
}

bool Gl2dBackend::read_pixels_rgba(const SDL_Rect* area, uint8_t* out_rgba, int32_t pitch) {
    if (gl_ctx_ == nullptr || out_rgba == nullptr) return false;
    flush();

    int32_t cur_w = 0;
    int32_t cur_h = 0;
    const GlTexture* target = find_texture(current_target_);
    if (target != nullptr) {
        cur_w = target->w;
        cur_h = target->h;
    } else {
        get_output_size(cur_w, cur_h);
    }
    if (cur_w <= 0 || cur_h <= 0) return false;

    const SDL_Rect r = area != nullptr ? *area : SDL_Rect{0, 0, cur_w, cur_h};
    if (r.w <= 0 || r.h <= 0 || r.x < 0 || r.y < 0 || r.x + r.w > cur_w || r.y + r.h > cur_h) {
        last_error_ = "read_pixels_rgba area out of bounds";
        return false;
    }

    const size_t row_bytes = static_cast<size_t>(r.w) * 4u;
    if (pitch < static_cast<int32_t>(row_bytes)) {
        last_error_ = "read_pixels_rgba pitch too small";
        return false;
    }

    gl::bind_framebuffer(gl::kFramebuffer, active_fbo());
    gl::pixel_store_i(gl::kPackAlignment, 1);
    while (gl::get_error() != gl::kNoError) {}

    if (target != nullptr) {
        // Offscreen FBO is already stored top-down (flip_y == -1.0 during rendering).
        if (static_cast<size_t>(pitch) == row_bytes) {
            gl::read_pixels(r.x, r.y, r.w, r.h, gl::kRgba, gl::kUnsignedByte, out_rgba);
        } else {
            std::vector<uint8_t> tmp(row_bytes * static_cast<size_t>(r.h));
            gl::read_pixels(r.x, r.y, r.w, r.h, gl::kRgba, gl::kUnsignedByte, tmp.data());
            for (int32_t row = 0; row < r.h; ++row) {
                std::memcpy(out_rgba + static_cast<size_t>(row) * static_cast<size_t>(pitch),
                            tmp.data() + static_cast<size_t>(row) * row_bytes,
                            row_bytes);
            }
        }
    } else {
        // Default backbuffer is stored bottom-up by OpenGL: flip rows into top-down RGBA8.
        const int32_t gl_y = cur_h - (r.y + r.h);
        std::vector<uint8_t> tmp(row_bytes * static_cast<size_t>(r.h));
        gl::read_pixels(r.x, gl_y, r.w, r.h, gl::kRgba, gl::kUnsignedByte, tmp.data());
        for (int32_t row = 0; row < r.h; ++row) {
            std::memcpy(out_rgba + static_cast<size_t>(row) * static_cast<size_t>(pitch),
                        tmp.data() + static_cast<size_t>(r.h - 1 - row) * row_bytes,
                        row_bytes);
        }
    }

    return gl::get_error() == gl::kNoError;
}

bool Gl2dBackend::set_swap_interval(int32_t interval) {
    if (gl_ctx_ == nullptr || window_ == nullptr) return false;
#if defined(__EMSCRIPTEN__)
    (void)interval;
    return false;
#else
    if (SDL_GL_GetCurrentContext() != gl_ctx_ || SDL_GL_GetCurrentWindow() != window_) {
        if (SDL_GL_MakeCurrent(window_, gl_ctx_) != 0) return false;
    }
    return SDL_GL_SetSwapInterval(static_cast<int>(interval)) == 0;
#endif
}

int32_t Gl2dBackend::swap_interval() const noexcept {
    if (gl_ctx_ == nullptr || window_ == nullptr) return 0;
#if defined(__EMSCRIPTEN__)
    return 1;
#else
    return static_cast<int32_t>(SDL_GL_GetSwapInterval());
#endif
}

void Gl2dBackend::enforce_opaque_default_backbuffer_alpha() {
    if (gl_ctx_ == nullptr) return;
    const uint32_t prev_fbo = active_fbo();
    if (prev_fbo != 0) gl::bind_framebuffer(gl::kFramebuffer, 0);
    // DWM sees the whole extended frame, including bars outside the canvas and any UI clip.
    gl::disable(gl::kScissorTest);
    gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kTrue);
    gl::clear_color(0.0f, 0.0f, 0.0f, 1.0f);
    gl::clear(gl::kColorBufferBit);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    if (prev_fbo != 0) gl::bind_framebuffer(gl::kFramebuffer, prev_fbo);
}

void Gl2dBackend::present() {
    if (gl_ctx_ == nullptr || window_ == nullptr) return;
    flush();
    if (opaque_backbuffer_alpha_) enforce_opaque_default_backbuffer_alpha();
    if (present_sync_) {
        gl::finish();
        SDL_GL_SwapWindow(window_);
        gl::flush();
        flush_win32_dwm_composition();
        present_sync_ = false;
        return;
    }
    SDL_GL_SwapWindow(window_);
}

#if defined(_WIN32) && !defined(__EMSCRIPTEN__)
namespace {

struct DwmMargins { int cxLeftWidth, cxRightWidth, cyTopHeight, cyBottomHeight; };
constexpr DWORD kDwmwaWindowCornerPreference = 33u;
constexpr DWORD kDwmwaBorderColor = 34u;
constexpr DWORD kDwmwcpDefault = 0u;
constexpr DWORD kDwmwcpDoNotRound = 1u;
constexpr DWORD kDwmwaColorNone = 0xFFFFFFFEu;
constexpr DWORD kDwmwaColorDefault = 0xFFFFFFFFu;

template <typename Fn>
Fn resolve_dwm_proc(HMODULE module, const char* name) noexcept {
    const FARPROC address = GetProcAddress(module, name);
    Fn fn = nullptr;
    static_assert(sizeof(fn) == sizeof(address));
    std::memcpy(&fn, &address, sizeof(fn));
    return fn;
}

struct Win32DwmApi {
    HRESULT (WINAPI *extend)(HWND, const DwmMargins*) = nullptr;
    HRESULT (WINAPI *set_attribute)(HWND, DWORD, const void*, DWORD) = nullptr;
    HRESULT (WINAPI *flush)() = nullptr;

    Win32DwmApi() noexcept {
        HMODULE module = GetModuleHandleW(L"dwmapi.dll");
        if (!module) {
#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
            constexpr DWORD kLoadLibrarySearchSystem32 = 0x00000800u;
#else
            constexpr DWORD kLoadLibrarySearchSystem32 = LOAD_LIBRARY_SEARCH_SYSTEM32;
#endif
            module = LoadLibraryExW(L"dwmapi.dll", nullptr, kLoadLibrarySearchSystem32);
        }
        if (!module) return;
        extend = resolve_dwm_proc<decltype(extend)>(module, "DwmExtendFrameIntoClientArea");
        set_attribute = resolve_dwm_proc<decltype(set_attribute)>(module, "DwmSetWindowAttribute");
        flush = resolve_dwm_proc<decltype(flush)>(module, "DwmFlush");
    }
};

const Win32DwmApi& win32_dwm_api() noexcept {
    static const Win32DwmApi instance;
    return instance;
}

}  // namespace

bool apply_win32_dwm_composition(SDL_Window* window, const Win32DwmCompositionPlan& plan) noexcept {
    if (!window) return false;
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS || !info.info.win.window) {
        return false;
    }

    const HWND hwnd = info.info.win.window;
    const auto& api = win32_dwm_api();
    // Older Windows versions can support frame extension without the Windows 11 attributes.
    if (api.set_attribute) {
        const DWORD corners = plan.disable_rounded_corners ? kDwmwcpDoNotRound : kDwmwcpDefault;
        const DWORD border = plan.hide_window_border ? kDwmwaColorNone : kDwmwaColorDefault;
        api.set_attribute(hwnd, kDwmwaWindowCornerPreference, &corners, static_cast<DWORD>(sizeof(corners)));
        api.set_attribute(hwnd, kDwmwaBorderColor, &border, static_cast<DWORD>(sizeof(border)));
    }
    const int margin = plan.frame_margin;
    const DwmMargins margins{margin, margin, margin, margin};
    return api.extend && api.extend(hwnd, &margins) == S_OK;
}

void flush_win32_dwm_composition() noexcept {
    const auto& api = win32_dwm_api();
    if (api.flush) api.flush();
}
#else
bool apply_win32_dwm_composition(SDL_Window*, const Win32DwmCompositionPlan&) noexcept { return false; }
void flush_win32_dwm_composition() noexcept {}
#endif

}  // namespace ants::app
