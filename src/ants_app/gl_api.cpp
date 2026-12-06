// Runtime OpenGL 3.3 Core symbol resolver via SDL_GL_GetProcAddress (desktop) and no-op entry point on Emscripten WebGL2.

#include "ants_app/gl_api.hpp"

#include <cstring>

#if !defined(__EMSCRIPTEN__)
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
#if !defined(__EMSCRIPTEN__)
    g_funcs = Functions{};
#endif
}

bool load(std::string* missing_out) {
    if (missing_out != nullptr) missing_out->clear();
#if defined(__EMSCRIPTEN__)
    g_loaded = true;
    return true;
#else
    Functions f{};
    bool ok = true;
    auto load_one = [&](const char* name, auto& member) {
        if (!resolve_proc(name, member, missing_out)) ok = false;
    };

    load_one("glGetError", f.GetError);
    load_one("glGetIntegerv", f.GetIntegerv);
    load_one("glGetString", f.GetString);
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
    load_one("glReadPixels", f.ReadPixels);
    load_one("glFinish", f.Finish);
    load_one("glFlush", f.Flush);

    if (!ok) {
        g_funcs = Functions{};
        g_loaded = false;
        return false;
    }
    g_funcs = f;
    g_loaded = true;
    return true;
#endif
}

}  // namespace ants::gl
