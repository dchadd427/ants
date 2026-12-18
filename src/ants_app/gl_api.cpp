// Runtime OpenGL 3.3 Core symbol resolver via SDL_GL_GetProcAddress (desktop) and no-op entry point on Emscripten WebGL2.

#include "ants_app/gl_api.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__EMSCRIPTEN__)
  #include <emscripten/html5.h>
#else
  #if defined(__has_include)
    #if __has_include(<SDL.h>)
      #include <SDL.h>
    #elif __has_include(<SDL2/SDL.h>)
      #include <SDL2/SDL.h>
    #endif
  #else
    #include <SDL2/SDL.h>
  #endif
#endif

namespace ants::gl {

namespace {

bool g_loaded = false;
bool g_aniso_probed = false;
float g_max_anisotropy = 1.0f;

#if !defined(__EMSCRIPTEN__)
Functions g_funcs{};

template <typename Fn>
bool resolve_proc(const char* name, Fn& out, std::string* missing_out) {
    static_assert(sizeof(Fn) == sizeof(void*), "function pointer size must match void*");
    void* raw = SDL_GL_GetProcAddress(name);
    if (raw == nullptr) {
        out = nullptr;
        if (missing_out != nullptr) {
            if (!missing_out->empty()) *missing_out += ", ";
            *missing_out += name;
        }
        return false;
    }
    std::memcpy(&out, &raw, sizeof(Fn));
    return true;
}

void probe_anisotropy_locked() noexcept {
    g_max_anisotropy = 1.0f;
    g_aniso_probed = true;
    if (!g_loaded || g_funcs.GetIntegerv == nullptr || g_funcs.GetStringi == nullptr ||
        g_funcs.GetFloatv == nullptr || g_funcs.TexParameterf == nullptr || g_funcs.GetError == nullptr) {
        return;
    }
    // Drain pre-existing errors so we only test our own extension query.
    while (g_funcs.GetError() != kNoError) {}
    GLint num_ext = 0;
    g_funcs.GetIntegerv(kNumExtensions, &num_ext);
    if (g_funcs.GetError() != kNoError || num_ext <= 0) return;

    bool supported = false;
    for (GLint i = 0; i < num_ext; ++i) {
        const GLubyte* raw = g_funcs.GetStringi(kExtensions, static_cast<GLuint>(i));
        if (raw == nullptr) continue;
        const char* ext = reinterpret_cast<const char*>(raw);
        if (std::strcmp(ext, "GL_EXT_texture_filter_anisotropic") == 0 ||
            std::strcmp(ext, "GL_ARB_texture_filter_anisotropic") == 0) {
            supported = true;
            break;
        }
    }
    if (!supported) return;

    GLfloat max_val = 1.0f;
    g_funcs.GetFloatv(kMaxTextureMaxAnisotropy, &max_val);
    if (g_funcs.GetError() == kNoError && std::isfinite(max_val) && max_val > 1.0f) {
        g_max_anisotropy = std::clamp(static_cast<float>(max_val), 1.0f, 16.0f);
    }
}
#else
void probe_anisotropy_locked() noexcept {
    g_max_anisotropy = 1.0f;
    const EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_get_current_context();
    if (ctx <= 0) {
        return;
    }
    g_aniso_probed = true;
    const bool enabled =
        (emscripten_webgl_enable_extension(ctx, "EXT_texture_filter_anisotropic") != 0) ||
        (emscripten_webgl_enable_extension(ctx, "WEBKIT_EXT_texture_filter_anisotropic") != 0) ||
        (emscripten_webgl_enable_extension(ctx, "MOZ_EXT_texture_filter_anisotropic") != 0);
    if (!enabled) return;

    while (::glGetError() != GL_NO_ERROR) {}
    GLfloat max_val = 1.0f;
    ::glGetFloatv(kMaxTextureMaxAnisotropy, &max_val);
    if (::glGetError() == GL_NO_ERROR && std::isfinite(max_val) && max_val > 1.0f) {
        g_max_anisotropy = std::clamp(static_cast<float>(max_val), 1.0f, 16.0f);
    }
}
#endif

}  // namespace

#if !defined(__EMSCRIPTEN__)
const Functions& funcs() noexcept {
    return g_funcs;
}
#endif

bool loaded() noexcept {
    return g_loaded;
}

void reset() noexcept {
    g_loaded = false;
    g_aniso_probed = false;
    g_max_anisotropy = 1.0f;
#if !defined(__EMSCRIPTEN__)
    g_funcs = Functions{};
#endif
}

float max_anisotropy() noexcept {
    if (!g_loaded) return 1.0f;
    if (!g_aniso_probed) {
        probe_anisotropy_locked();
    }
    return g_max_anisotropy;
}

void apply_anisotropy(GLenum target, float desired_samples) noexcept {
    if (!g_loaded) return;
    const float max_val = max_anisotropy();
    if (max_val <= 1.0f) return;
    const float clamped = std::clamp(desired_samples, 1.0f, max_val);
    tex_parameter_f(target, kTextureMaxAnisotropy, clamped);
}

bool load(std::string* missing_out) {
    if (missing_out != nullptr) missing_out->clear();
    g_aniso_probed = false;
    g_max_anisotropy = 1.0f;
#if defined(__EMSCRIPTEN__)
    g_loaded = true;
    probe_anisotropy_locked();
    return true;
#else
    Functions f{};
    bool ok = true;
    auto load_one = [&](const char* name, auto& member) {
        if (!resolve_proc(name, member, missing_out)) ok = false;
    };

    load_one("glGetError", f.GetError);
    load_one("glGetIntegerv", f.GetIntegerv);
    load_one("glGetFloatv", f.GetFloatv);
    load_one("glGetString", f.GetString);
    resolve_proc("glGetStringi", f.GetStringi, nullptr);
    load_one("glEnable", f.Enable);
    load_one("glDisable", f.Disable);
    load_one("glBlendFunc", f.BlendFunc);
    load_one("glBlendFuncSeparate", f.BlendFuncSeparate);
    load_one("glBlendEquation", f.BlendEquation);
    load_one("glDepthMask", f.DepthMask);
    load_one("glDepthFunc", f.DepthFunc);
    load_one("glDepthRange", f.DepthRange);
    load_one("glCullFace", f.CullFace);
    load_one("glFrontFace", f.FrontFace);
    load_one("glPolygonOffset", f.PolygonOffset);
    load_one("glColorMask", f.ColorMask);
    load_one("glViewport", f.Viewport);
    load_one("glScissor", f.Scissor);
    load_one("glClearColor", f.ClearColor);
    load_one("glClearDepth", f.ClearDepth);
    load_one("glClear", f.Clear);

    load_one("glGenTextures", f.GenTextures);
    load_one("glDeleteTextures", f.DeleteTextures);
    load_one("glBindTexture", f.BindTexture);
    load_one("glActiveTexture", f.ActiveTexture);
    load_one("glTexImage2D", f.TexImage2D);
    load_one("glTexSubImage2D", f.TexSubImage2D);
    load_one("glTexImage3D", f.TexImage3D);
    load_one("glTexSubImage3D", f.TexSubImage3D);
    load_one("glTexParameteri", f.TexParameteri);
    load_one("glTexParameterf", f.TexParameterf);
    load_one("glGenerateMipmap", f.GenerateMipmap);
    load_one("glPixelStorei", f.PixelStorei);

    load_one("glGenBuffers", f.GenBuffers);
    load_one("glDeleteBuffers", f.DeleteBuffers);
    load_one("glBindBuffer", f.BindBuffer);
    load_one("glBufferData", f.BufferData);
    load_one("glBufferSubData", f.BufferSubData);
    load_one("glBindBufferBase", f.BindBufferBase);

    load_one("glGenVertexArrays", f.GenVertexArrays);
    load_one("glDeleteVertexArrays", f.DeleteVertexArrays);
    load_one("glBindVertexArray", f.BindVertexArray);
    load_one("glEnableVertexAttribArray", f.EnableVertexAttribArray);
    load_one("glDisableVertexAttribArray", f.DisableVertexAttribArray);
    load_one("glVertexAttribPointer", f.VertexAttribPointer);
    load_one("glVertexAttribIPointer", f.VertexAttribIPointer);
    load_one("glVertexAttribDivisor", f.VertexAttribDivisor);

    load_one("glCreateShader", f.CreateShader);
    load_one("glDeleteShader", f.DeleteShader);
    load_one("glShaderSource", f.ShaderSource);
    load_one("glCompileShader", f.CompileShader);
    load_one("glGetShaderiv", f.GetShaderiv);
    load_one("glGetShaderInfoLog", f.GetShaderInfoLog);
    load_one("glCreateProgram", f.CreateProgram);
    load_one("glDeleteProgram", f.DeleteProgram);
    load_one("glAttachShader", f.AttachShader);
    load_one("glLinkProgram", f.LinkProgram);
    load_one("glGetProgramiv", f.GetProgramiv);
    load_one("glGetProgramInfoLog", f.GetProgramInfoLog);
    load_one("glUseProgram", f.UseProgram);
    load_one("glGetUniformLocation", f.GetUniformLocation);
    load_one("glGetUniformBlockIndex", f.GetUniformBlockIndex);
    load_one("glUniformBlockBinding", f.UniformBlockBinding);
    load_one("glUniform1i", f.Uniform1i);
    load_one("glUniform1f", f.Uniform1f);
    load_one("glUniform2f", f.Uniform2f);
    load_one("glUniform3f", f.Uniform3f);
    load_one("glUniform4f", f.Uniform4f);
    load_one("glUniform3fv", f.Uniform3fv);
    load_one("glUniform4fv", f.Uniform4fv);
    load_one("glUniformMatrix4fv", f.UniformMatrix4fv);

    load_one("glDrawArrays", f.DrawArrays);
    load_one("glDrawElements", f.DrawElements);
    load_one("glDrawArraysInstanced", f.DrawArraysInstanced);
    load_one("glDrawElementsInstanced", f.DrawElementsInstanced);

    load_one("glGenFramebuffers", f.GenFramebuffers);
    load_one("glDeleteFramebuffers", f.DeleteFramebuffers);
    load_one("glBindFramebuffer", f.BindFramebuffer);
    load_one("glFramebufferTexture2D", f.FramebufferTexture2D);
    load_one("glFramebufferTextureLayer", f.FramebufferTextureLayer);
    load_one("glFramebufferRenderbuffer", f.FramebufferRenderbuffer);
    load_one("glDrawBuffers", f.DrawBuffers);
    load_one("glReadBuffer", f.ReadBuffer);
    load_one("glCheckFramebufferStatus", f.CheckFramebufferStatus);
    load_one("glBlitFramebuffer", f.BlitFramebuffer);
    load_one("glGenRenderbuffers", f.GenRenderbuffers);
    load_one("glDeleteRenderbuffers", f.DeleteRenderbuffers);
    load_one("glBindRenderbuffer", f.BindRenderbuffer);
    load_one("glRenderbufferStorage", f.RenderbufferStorage);
    load_one("glRenderbufferStorageMultisample", f.RenderbufferStorageMultisample);
    load_one("glReadPixels", f.ReadPixels);
    load_one("glFinish", f.Finish);
    load_one("glFlush", f.Flush);
    resolve_proc("glGenQueries", f.GenQueries, nullptr);
    resolve_proc("glDeleteQueries", f.DeleteQueries, nullptr);
    resolve_proc("glBeginQuery", f.BeginQuery, nullptr);
    resolve_proc("glEndQuery", f.EndQuery, nullptr);
    resolve_proc("glGetQueryObjectuiv", f.GetQueryObjectuiv, nullptr);
    resolve_proc("glGetQueryObjectui64v", f.GetQueryObjectui64v, nullptr);
    resolve_proc("glFenceSync", f.FenceSync, nullptr);
    resolve_proc("glClientWaitSync", f.ClientWaitSync, nullptr);
    resolve_proc("glDeleteSync", f.DeleteSync, nullptr);
    resolve_proc("glGetBufferSubData", f.GetBufferSubData, nullptr);

    if (!ok) {
        g_funcs = Functions{};
        g_loaded = false;
        return false;
    }
    g_funcs = f;
    g_loaded = true;
    probe_anisotropy_locked();
    return true;
#endif
}

}  // namespace ants::gl
