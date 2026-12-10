#pragma once

// Shared GLSL 330 Core (desktop) / GLSL 300 ES (WebGL2 under Emscripten) shader compiler, uniform helpers,
// and RAII program / UBO wrappers built strictly on ants::gl::* (zero desktop system GL headers).

#include "ants_app/gl_api.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ants::app::render3d {

enum class ShaderStage : uint8_t {
    Vertex,
    Fragment
};

/// Prepends the platform GLSL version & precision preamble (`#version 330 core` on desktop vs
/// `#version 300 es` + `precision highp` qualifiers on ES300/WebGL2) to a shared shader body.
/// Pure CPU helper exposed for unit testing across both desktop and ES300 targets.
std::string preprocess_glsl(const char* body, ShaderStage stage, bool es300, const char* defines = nullptr);

/// Returns true when compiling for Emscripten / WebGL2 (`#version 300 es`), false for desktop GL 3.3 Core.
constexpr bool use_glsl_es300() noexcept {
#if defined(__EMSCRIPTEN__)
    return true;
#else
    return false;
#endif
}

/// Move-only RAII OpenGL shader program with cached uniform locations and detailed compile/link diagnostics.
class GlShaderProgram {
public:
    GlShaderProgram() = default;
    ~GlShaderProgram();

    GlShaderProgram(const GlShaderProgram&) = delete;
    GlShaderProgram& operator=(const GlShaderProgram&) = delete;
    GlShaderProgram(GlShaderProgram&& other) noexcept;
    GlShaderProgram& operator=(GlShaderProgram&& other) noexcept;

    bool compile(const char* name,
                 const char* vs_body,
                 const char* fs_body,
                 std::string* error_out = nullptr,
                 const char* defines = nullptr);
    void destroy() noexcept;

    gl::GLuint id() const noexcept { return program_; }
    explicit operator bool() const noexcept { return program_ != 0u; }

    void use() const noexcept;
    gl::GLint uniform_loc(const char* name) const;
    size_t cached_uniform_count() const noexcept { return uniform_cache_count_; }
    uint64_t uniform_gl_queries() const noexcept { return uniform_gl_queries_; }
    bool bind_uniform_block(const char* block_name, gl::GLuint binding_point) const;

    void set_int(const char* name, gl::GLint v) const;
    void set_float(const char* name, float v) const;
    void set_vec2(const char* name, float x, float y) const;
    void set_vec3(const char* name, float x, float y, float z) const;
    void set_vec3(const char* name, const float* xyz) const;
    void set_vec4(const char* name, float x, float y, float z, float w) const;
    void set_vec4(const char* name, const float* xyzw) const;
    void set_vec3_array(const char* name, gl::GLsizei count, const float* data) const;
    void set_vec4_array(const char* name, gl::GLsizei count, const float* data) const;
    void set_mat4(const char* name, const float* m16) const;

private:
    struct UniformSlot {
        uint64_t hash{0u};
        std::string name;
        gl::GLint loc{-1};
        bool occupied{false};
    };

    void rehash_uniform_cache(size_t new_cap) const;

    gl::GLuint program_{0};
    mutable std::vector<UniformSlot> uniform_cache_;
    mutable size_t uniform_cache_count_{0u};
    mutable uint64_t uniform_gl_queries_{0u};
};

/// Move-only RAII OpenGL Uniform Buffer Object (`GL_UNIFORM_BUFFER`).
class GlUniformBuffer {
public:
    GlUniformBuffer() = default;
    ~GlUniformBuffer();

    GlUniformBuffer(const GlUniformBuffer&) = delete;
    GlUniformBuffer& operator=(const GlUniformBuffer&) = delete;
    GlUniformBuffer(GlUniformBuffer&& other) noexcept;
    GlUniformBuffer& operator=(GlUniformBuffer&& other) noexcept;

    bool create(size_t size_bytes, const void* initial_data = nullptr, gl::GLenum usage = gl::kDynamicDraw);
    void upload(const void* data, size_t size_bytes, size_t offset_bytes = 0) const;
    void bind_base(gl::GLuint binding_point) const noexcept;
    void destroy() noexcept;

    gl::GLuint id() const noexcept { return buffer_; }
    size_t size() const noexcept { return size_bytes_; }
    explicit operator bool() const noexcept { return buffer_ != 0u; }

private:
    gl::GLuint buffer_{0};
    size_t size_bytes_{0};
};

}  // namespace ants::app::render3d
