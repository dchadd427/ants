#pragma once

// Self-contained OpenGL 3.3 Core (desktop) / OpenGL ES 3.0 (WebGL2 under Emscripten) entry points and constants.
// Desktop builds intentionally avoid system GL and platform headers so
// Linux CI builds with libsdl2-dev alone and every platform resolves symbols strictly through SDL_GL_GetProcAddress.

#include <cstddef>
#include <cstdint>
#include <string>

#if defined(__EMSCRIPTEN__)
  #include <GLES3/gl3.h>
#endif

namespace ants::gl {

#if defined(__EMSCRIPTEN__)

using GLboolean  = ::GLboolean;
using GLbyte     = ::GLbyte;
using GLubyte    = ::GLubyte;
using GLshort    = ::GLshort;
using GLushort   = ::GLushort;
using GLint      = ::GLint;
using GLuint     = ::GLuint;
using GLsizei    = ::GLsizei;
using GLenum     = ::GLenum;
using GLbitfield = ::GLbitfield;
using GLfloat    = ::GLfloat;
using GLchar     = ::GLchar;
using GLintptr   = ::GLintptr;
using GLsizeiptr = ::GLsizeiptr;

#else

#if defined(_WIN32)
  #define ANTS_GL_APIENTRY __stdcall
#else
  #define ANTS_GL_APIENTRY
#endif

using GLboolean  = uint8_t;
using GLbyte     = int8_t;
using GLubyte    = uint8_t;
using GLshort    = int16_t;
using GLushort   = uint16_t;
using GLint      = int32_t;
using GLuint     = uint32_t;
using GLsizei    = int32_t;
using GLenum     = uint32_t;
using GLbitfield = uint32_t;
using GLfloat    = float;
using GLdouble   = double;
using GLchar     = char;
using GLintptr   = std::ptrdiff_t;
using GLsizeiptr = std::ptrdiff_t;

// Core booleans & error codes
inline constexpr GLboolean kFalse   = 0;
inline constexpr GLboolean kTrue    = 1;
inline constexpr GLenum kNoError    = 0;
inline constexpr GLenum kNone       = 0;

// Clear buffer masks
inline constexpr GLbitfield kDepthBufferBit   = 0x00000100u;
inline constexpr GLbitfield kStencilBufferBit = 0x00000400u;
inline constexpr GLbitfield kColorBufferBit   = 0x00004000u;

// Primitives
inline constexpr GLenum kPoints        = 0x0000u;
inline constexpr GLenum kLines         = 0x0001u;
inline constexpr GLenum kLineStrip     = 0x0003u;
inline constexpr GLenum kTriangles     = 0x0004u;
inline constexpr GLenum kTriangleStrip = 0x0005u;
inline constexpr GLenum kTriangleFan   = 0x0006u;

// Depth / stencil / alpha test functions
inline constexpr GLenum kLess    = 0x0201u;
inline constexpr GLenum kLequal  = 0x0203u;
inline constexpr GLenum kGreater = 0x0204u;
inline constexpr GLenum kGequal  = 0x0206u;
inline constexpr GLenum kAlways  = 0x0207u;

// Blending factors & equations
inline constexpr GLenum kZero              = 0x0000u;
inline constexpr GLenum kOne               = 0x0001u;
inline constexpr GLenum kSrcColor          = 0x0300u;
inline constexpr GLenum kOneMinusSrcColor  = 0x0301u;
inline constexpr GLenum kSrcAlpha          = 0x0302u;
inline constexpr GLenum kOneMinusSrcAlpha  = 0x0303u;
inline constexpr GLenum kDstAlpha          = 0x0304u;
inline constexpr GLenum kOneMinusDstAlpha  = 0x0305u;
inline constexpr GLenum kDstColor          = 0x0306u;
inline constexpr GLenum kOneMinusDstColor  = 0x0307u;
inline constexpr GLenum kFuncAdd           = 0x8006u;

// Face culling & winding
inline constexpr GLenum kFront = 0x0404u;
inline constexpr GLenum kBack  = 0x0405u;
inline constexpr GLenum kCw    = 0x0900u;
inline constexpr GLenum kCcw   = 0x0901u;

// Enable / disable capabilities
inline constexpr GLenum kCullFace          = 0x0B44u;
inline constexpr GLenum kDepthTest         = 0x0B71u;
inline constexpr GLenum kBlend             = 0x0BE2u;
inline constexpr GLenum kScissorTest       = 0x0C11u;
inline constexpr GLenum kClipDistance0     = 0x3000u;
inline constexpr GLenum kPolygonOffsetFill = 0x8037u;

// Queries & pixel store
inline constexpr GLenum kViewport               = 0x0BA2u;
inline constexpr GLenum kScissorBox             = 0x0C10u;
inline constexpr GLenum kUnpackAlignment        = 0x0CF5u;
inline constexpr GLenum kPackAlignment          = 0x0D05u;
inline constexpr GLenum kMaxTextureSize         = 0x0D33u;
inline constexpr GLenum kMaxSamples             = 0x8D57u;
inline constexpr GLenum kVendor                 = 0x1F00u;
inline constexpr GLenum kRenderer               = 0x1F01u;
inline constexpr GLenum kVersion                = 0x1F02u;
inline constexpr GLenum kExtensions             = 0x1F03u;
inline constexpr GLenum kNumExtensions          = 0x821Du;
inline constexpr GLenum kShadingLanguageVersion = 0x8B8Cu;

// Data types
inline constexpr GLenum kByte            = 0x1400u;
inline constexpr GLenum kUnsignedByte    = 0x1401u;
inline constexpr GLenum kShort           = 0x1402u;
inline constexpr GLenum kUnsignedShort   = 0x1403u;
inline constexpr GLenum kInt             = 0x1404u;
inline constexpr GLenum kUnsignedInt     = 0x1405u;
inline constexpr GLenum kFloat           = 0x1406u;
inline constexpr GLenum kUnsignedInt24_8 = 0x84FAu;

// Textures & samplers
inline constexpr GLenum kTexture2D             = 0x0DE1u;
inline constexpr GLenum kTexture2DArray        = 0x8C1Au;
inline constexpr GLenum kTexture0              = 0x84C0u;
inline constexpr GLenum kTexture1              = 0x84C1u;
inline constexpr GLenum kTexture2              = 0x84C2u;
inline constexpr GLenum kTexture3              = 0x84C3u;
inline constexpr GLenum kTexture4              = 0x84C4u;
inline constexpr GLenum kTexture5              = 0x84C5u;
inline constexpr GLenum kTexture6              = 0x84C6u;
inline constexpr GLenum kTexture7              = 0x84C7u;
inline constexpr GLenum kTexture8              = 0x84C8u;
inline constexpr GLenum kTextureMagFilter      = 0x2800u;
inline constexpr GLenum kTextureMinFilter      = 0x2801u;
inline constexpr GLenum kTextureBaseLevel      = 0x813Cu;
inline constexpr GLenum kTextureMaxLevel       = 0x813Du;
inline constexpr GLenum kTextureWrapS          = 0x2802u;
inline constexpr GLenum kTextureWrapT          = 0x2803u;
inline constexpr GLenum kNearest               = 0x2600u;
inline constexpr GLenum kLinear                = 0x2601u;
inline constexpr GLenum kNearestMipmapNearest  = 0x2700u;
inline constexpr GLenum kLinearMipmapNearest   = 0x2701u;
inline constexpr GLenum kNearestMipmapLinear   = 0x2702u;
inline constexpr GLenum kLinearMipmapLinear    = 0x2703u;
inline constexpr GLenum kRepeat                = 0x2901u;
inline constexpr GLenum kMirroredRepeat        = 0x8370u;
inline constexpr GLenum kClampToEdge           = 0x812Fu;
inline constexpr GLenum kTextureCompareMode    = 0x884Cu;
inline constexpr GLenum kTextureCompareFunc    = 0x884Du;
inline constexpr GLenum kCompareRefToTexture   = 0x884Eu;
inline constexpr GLenum kTextureMaxAnisotropy    = 0x84FEu;
inline constexpr GLenum kMaxTextureMaxAnisotropy = 0x84FFu;

// Pixel / internal formats
inline constexpr GLenum kRed               = 0x1903u;
inline constexpr GLenum kRgb               = 0x1907u;
inline constexpr GLenum kRgba              = 0x1908u;
inline constexpr GLenum kDepthComponent    = 0x1902u;
inline constexpr GLenum kR8                = 0x8229u;
inline constexpr GLenum kRgb8              = 0x8051u;
inline constexpr GLenum kRgba16f           = 0x881Au;
inline constexpr GLenum kRgba8             = 0x8058u;
inline constexpr GLenum kSrgb8Alpha8       = 0x8C43u;
inline constexpr GLenum kRgba32f           = 0x8814u;
inline constexpr GLenum kDepthComponent24  = 0x81A6u;
inline constexpr GLenum kDepthStencil      = 0x84F9u;
inline constexpr GLenum kDepth24Stencil8   = 0x88F0u;

// Buffer objects
inline constexpr GLenum kArrayBuffer        = 0x8892u;
inline constexpr GLenum kElementArrayBuffer = 0x8893u;
inline constexpr GLenum kUniformBuffer      = 0x8A11u;
inline constexpr GLenum kStreamDraw         = 0x88E0u;
inline constexpr GLenum kStaticDraw         = 0x88E4u;
inline constexpr GLenum kDynamicDraw        = 0x88E8u;

// Shaders & programs
inline constexpr GLenum kFragmentShader = 0x8B30u;
inline constexpr GLenum kVertexShader   = 0x8B31u;
inline constexpr GLenum kCompileStatus  = 0x8B81u;
inline constexpr GLenum kLinkStatus     = 0x8B82u;
inline constexpr GLenum kInfoLogLength  = 0x8B84u;
inline constexpr GLuint kInvalidIndex   = 0xFFFFFFFFu;

// Framebuffers & renderbuffers
inline constexpr GLenum kFramebuffer             = 0x8D40u;
inline constexpr GLenum kRenderbuffer            = 0x8D41u;
inline constexpr GLenum kReadFramebuffer         = 0x8CA8u;
inline constexpr GLenum kDrawFramebuffer         = 0x8CA9u;
inline constexpr GLenum kFramebufferBinding      = 0x8CA6u;
inline constexpr GLenum kFramebufferComplete     = 0x8CD5u;
inline constexpr GLenum kColorAttachment0        = 0x8CE0u;
inline constexpr GLenum kDepthAttachment         = 0x8D00u;
inline constexpr GLenum kDepthStencilAttachment  = 0x821Au;

struct Functions {
    // State & queries
    GLenum (ANTS_GL_APIENTRY* GetError)() = nullptr;
    void (ANTS_GL_APIENTRY* GetIntegerv)(GLenum pname, GLint* data) = nullptr;
    void (ANTS_GL_APIENTRY* GetFloatv)(GLenum pname, GLfloat* data) = nullptr;
    const GLubyte* (ANTS_GL_APIENTRY* GetString)(GLenum name) = nullptr;
    const GLubyte* (ANTS_GL_APIENTRY* GetStringi)(GLenum name, GLuint index) = nullptr;
    void (ANTS_GL_APIENTRY* Enable)(GLenum cap) = nullptr;
    void (ANTS_GL_APIENTRY* Disable)(GLenum cap) = nullptr;
    void (ANTS_GL_APIENTRY* BlendFunc)(GLenum sfactor, GLenum dfactor) = nullptr;
    void (ANTS_GL_APIENTRY* BlendFuncSeparate)(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha) = nullptr;
    void (ANTS_GL_APIENTRY* BlendEquation)(GLenum mode) = nullptr;
    void (ANTS_GL_APIENTRY* DepthMask)(GLboolean flag) = nullptr;
    void (ANTS_GL_APIENTRY* DepthFunc)(GLenum func) = nullptr;
    void (ANTS_GL_APIENTRY* DepthRange)(GLdouble nearVal, GLdouble farVal) = nullptr;
    void (ANTS_GL_APIENTRY* CullFace)(GLenum mode) = nullptr;
    void (ANTS_GL_APIENTRY* FrontFace)(GLenum mode) = nullptr;
    void (ANTS_GL_APIENTRY* PolygonOffset)(GLfloat factor, GLfloat units) = nullptr;
    void (ANTS_GL_APIENTRY* ColorMask)(GLboolean r, GLboolean g, GLboolean b, GLboolean a) = nullptr;
    void (ANTS_GL_APIENTRY* Viewport)(GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
    void (ANTS_GL_APIENTRY* Scissor)(GLint x, GLint y, GLsizei width, GLsizei height) = nullptr;
    void (ANTS_GL_APIENTRY* ClearColor)(GLfloat r, GLfloat g, GLfloat b, GLfloat a) = nullptr;
    void (ANTS_GL_APIENTRY* ClearDepth)(GLdouble depth) = nullptr;
    void (ANTS_GL_APIENTRY* Clear)(GLbitfield mask) = nullptr;

    // Textures
    void (ANTS_GL_APIENTRY* GenTextures)(GLsizei n, GLuint* textures) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteTextures)(GLsizei n, const GLuint* textures) = nullptr;
    void (ANTS_GL_APIENTRY* BindTexture)(GLenum target, GLuint texture) = nullptr;
    void (ANTS_GL_APIENTRY* ActiveTexture)(GLenum texture) = nullptr;
    void (ANTS_GL_APIENTRY* TexImage2D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels) = nullptr;
    void (ANTS_GL_APIENTRY* TexSubImage2D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) = nullptr;
    void (ANTS_GL_APIENTRY* TexImage3D)(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void* pixels) = nullptr;
    void (ANTS_GL_APIENTRY* TexSubImage3D)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void* pixels) = nullptr;
    void (ANTS_GL_APIENTRY* TexParameteri)(GLenum target, GLenum pname, GLint param) = nullptr;
    void (ANTS_GL_APIENTRY* TexParameterf)(GLenum target, GLenum pname, GLfloat param) = nullptr;
    void (ANTS_GL_APIENTRY* GenerateMipmap)(GLenum target) = nullptr;
    void (ANTS_GL_APIENTRY* PixelStorei)(GLenum pname, GLint param) = nullptr;

    // Buffers
    void (ANTS_GL_APIENTRY* GenBuffers)(GLsizei n, GLuint* buffers) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteBuffers)(GLsizei n, const GLuint* buffers) = nullptr;
    void (ANTS_GL_APIENTRY* BindBuffer)(GLenum target, GLuint buffer) = nullptr;
    void (ANTS_GL_APIENTRY* BufferData)(GLenum target, GLsizeiptr size, const void* data, GLenum usage) = nullptr;
    void (ANTS_GL_APIENTRY* BufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, const void* data) = nullptr;
    void (ANTS_GL_APIENTRY* BindBufferBase)(GLenum target, GLuint index, GLuint buffer) = nullptr;

    // VAOs
    void (ANTS_GL_APIENTRY* GenVertexArrays)(GLsizei n, GLuint* arrays) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteVertexArrays)(GLsizei n, const GLuint* arrays) = nullptr;
    void (ANTS_GL_APIENTRY* BindVertexArray)(GLuint array) = nullptr;
    void (ANTS_GL_APIENTRY* EnableVertexAttribArray)(GLuint index) = nullptr;
    void (ANTS_GL_APIENTRY* DisableVertexAttribArray)(GLuint index) = nullptr;
    void (ANTS_GL_APIENTRY* VertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer) = nullptr;
    void (ANTS_GL_APIENTRY* VertexAttribIPointer)(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer) = nullptr;
    void (ANTS_GL_APIENTRY* VertexAttribDivisor)(GLuint index, GLuint divisor) = nullptr;

    // Shaders & programs
    GLuint (ANTS_GL_APIENTRY* CreateShader)(GLenum type) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteShader)(GLuint shader) = nullptr;
    void (ANTS_GL_APIENTRY* ShaderSource)(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length) = nullptr;
    void (ANTS_GL_APIENTRY* CompileShader)(GLuint shader) = nullptr;
    void (ANTS_GL_APIENTRY* GetShaderiv)(GLuint shader, GLenum pname, GLint* params) = nullptr;
    void (ANTS_GL_APIENTRY* GetShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog) = nullptr;
    GLuint (ANTS_GL_APIENTRY* CreateProgram)() = nullptr;
    void (ANTS_GL_APIENTRY* DeleteProgram)(GLuint program) = nullptr;
    void (ANTS_GL_APIENTRY* AttachShader)(GLuint program, GLuint shader) = nullptr;
    void (ANTS_GL_APIENTRY* LinkProgram)(GLuint program) = nullptr;
    void (ANTS_GL_APIENTRY* GetProgramiv)(GLuint program, GLenum pname, GLint* params) = nullptr;
    void (ANTS_GL_APIENTRY* GetProgramInfoLog)(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog) = nullptr;
    void (ANTS_GL_APIENTRY* UseProgram)(GLuint program) = nullptr;
    GLint (ANTS_GL_APIENTRY* GetUniformLocation)(GLuint program, const GLchar* name) = nullptr;
    GLuint (ANTS_GL_APIENTRY* GetUniformBlockIndex)(GLuint program, const GLchar* uniformBlockName) = nullptr;
    void (ANTS_GL_APIENTRY* UniformBlockBinding)(GLuint program, GLuint uniformBlockIndex, GLuint uniformBlockBinding) = nullptr;
    void (ANTS_GL_APIENTRY* Uniform1i)(GLint location, GLint v0) = nullptr;
    void (ANTS_GL_APIENTRY* Uniform1f)(GLint location, GLfloat v0) = nullptr;
    void (ANTS_GL_APIENTRY* Uniform2f)(GLint location, GLfloat v0, GLfloat v1) = nullptr;
    void (ANTS_GL_APIENTRY* Uniform3f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2) = nullptr;
    void (ANTS_GL_APIENTRY* Uniform4f)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) = nullptr;
    void (ANTS_GL_APIENTRY* Uniform3fv)(GLint location, GLsizei count, const GLfloat* value) = nullptr;
    void (ANTS_GL_APIENTRY* Uniform4fv)(GLint location, GLsizei count, const GLfloat* value) = nullptr;
    void (ANTS_GL_APIENTRY* UniformMatrix4fv)(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) = nullptr;

    // Drawing
    void (ANTS_GL_APIENTRY* DrawArrays)(GLenum mode, GLint first, GLsizei count) = nullptr;
    void (ANTS_GL_APIENTRY* DrawElements)(GLenum mode, GLsizei count, GLenum type, const void* indices) = nullptr;
    void (ANTS_GL_APIENTRY* DrawArraysInstanced)(GLenum mode, GLint first, GLsizei count, GLsizei instancecount) = nullptr;
    void (ANTS_GL_APIENTRY* DrawElementsInstanced)(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount) = nullptr;

    // Framebuffers, renderbuffers & readback
    void (ANTS_GL_APIENTRY* GenFramebuffers)(GLsizei n, GLuint* framebuffers) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteFramebuffers)(GLsizei n, const GLuint* framebuffers) = nullptr;
    void (ANTS_GL_APIENTRY* BindFramebuffer)(GLenum target, GLuint framebuffer) = nullptr;
    void (ANTS_GL_APIENTRY* FramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) = nullptr;
    void (ANTS_GL_APIENTRY* FramebufferTextureLayer)(GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer) = nullptr;
    void (ANTS_GL_APIENTRY* FramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer) = nullptr;
    void (ANTS_GL_APIENTRY* DrawBuffers)(GLsizei n, const GLenum* bufs) = nullptr;
    void (ANTS_GL_APIENTRY* ReadBuffer)(GLenum src) = nullptr;
    GLenum (ANTS_GL_APIENTRY* CheckFramebufferStatus)(GLenum target) = nullptr;
    void (ANTS_GL_APIENTRY* BlitFramebuffer)(GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter) = nullptr;
    void (ANTS_GL_APIENTRY* GenRenderbuffers)(GLsizei n, GLuint* renderbuffers) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteRenderbuffers)(GLsizei n, const GLuint* renderbuffers) = nullptr;
    void (ANTS_GL_APIENTRY* BindRenderbuffer)(GLenum target, GLuint renderbuffer) = nullptr;
    void (ANTS_GL_APIENTRY* RenderbufferStorage)(GLenum target, GLenum internalformat, GLsizei width, GLsizei height) = nullptr;
    void (ANTS_GL_APIENTRY* RenderbufferStorageMultisample)(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height) = nullptr;
    void (ANTS_GL_APIENTRY* ReadPixels)(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels) = nullptr;
    void (ANTS_GL_APIENTRY* Finish)() = nullptr;
    void (ANTS_GL_APIENTRY* Flush)() = nullptr;
    // Optional (GL 3.3 core): timer queries for the desktop per-pass profiler; may stay null.
    void (ANTS_GL_APIENTRY* GenQueries)(GLsizei n, GLuint* ids) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteQueries)(GLsizei n, const GLuint* ids) = nullptr;
    void (ANTS_GL_APIENTRY* BeginQuery)(GLenum target, GLuint id) = nullptr;
    void (ANTS_GL_APIENTRY* EndQuery)(GLenum target) = nullptr;
    void (ANTS_GL_APIENTRY* GetQueryObjectuiv)(GLuint id, GLenum pname, GLuint* params) = nullptr;
    void (ANTS_GL_APIENTRY* GetQueryObjectui64v)(GLuint id, GLenum pname, uint64_t* params) = nullptr;
    // Optional (GL 3.2 / 1.5 core): fence sync + buffer readback for asynchronous PBO transfers; may stay null.
    void* (ANTS_GL_APIENTRY* FenceSync)(GLenum condition, GLbitfield flags) = nullptr;
    GLenum (ANTS_GL_APIENTRY* ClientWaitSync)(void* sync, GLbitfield flags, uint64_t timeout) = nullptr;
    void (ANTS_GL_APIENTRY* DeleteSync)(void* sync) = nullptr;
    void (ANTS_GL_APIENTRY* GetBufferSubData)(GLenum target, GLintptr offset, GLsizeiptr size, void* data) = nullptr;
};

const Functions& funcs() noexcept;

#endif  // defined(__EMSCRIPTEN__)

#if defined(__EMSCRIPTEN__)
// Unified constants on Emscripten matching desktop names in ants::gl
inline constexpr GLboolean kFalse   = GL_FALSE;
inline constexpr GLboolean kTrue    = GL_TRUE;
inline constexpr GLenum kNoError    = GL_NO_ERROR;
inline constexpr GLenum kNone       = GL_NONE;

inline constexpr GLbitfield kDepthBufferBit   = GL_DEPTH_BUFFER_BIT;
inline constexpr GLbitfield kStencilBufferBit = GL_STENCIL_BUFFER_BIT;
inline constexpr GLbitfield kColorBufferBit   = GL_COLOR_BUFFER_BIT;

inline constexpr GLenum kPoints        = GL_POINTS;
inline constexpr GLenum kLines         = GL_LINES;
inline constexpr GLenum kLineStrip     = GL_LINE_STRIP;
inline constexpr GLenum kTriangles     = GL_TRIANGLES;
inline constexpr GLenum kTriangleStrip = GL_TRIANGLE_STRIP;
inline constexpr GLenum kTriangleFan   = GL_TRIANGLE_FAN;

inline constexpr GLenum kLess    = GL_LESS;
inline constexpr GLenum kLequal  = GL_LEQUAL;
inline constexpr GLenum kGreater = GL_GREATER;
inline constexpr GLenum kGequal  = GL_GEQUAL;
inline constexpr GLenum kAlways  = GL_ALWAYS;

inline constexpr GLenum kZero              = GL_ZERO;
inline constexpr GLenum kOne               = GL_ONE;
inline constexpr GLenum kSrcColor          = GL_SRC_COLOR;
inline constexpr GLenum kOneMinusSrcColor  = GL_ONE_MINUS_SRC_COLOR;
inline constexpr GLenum kSrcAlpha          = GL_SRC_ALPHA;
inline constexpr GLenum kOneMinusSrcAlpha  = GL_ONE_MINUS_SRC_ALPHA;
inline constexpr GLenum kDstAlpha          = GL_DST_ALPHA;
inline constexpr GLenum kOneMinusDstAlpha  = GL_ONE_MINUS_DST_ALPHA;
inline constexpr GLenum kDstColor          = GL_DST_COLOR;
inline constexpr GLenum kOneMinusDstColor  = GL_ONE_MINUS_DST_COLOR;
inline constexpr GLenum kFuncAdd           = GL_FUNC_ADD;

inline constexpr GLenum kFront = GL_FRONT;
inline constexpr GLenum kBack  = GL_BACK;
inline constexpr GLenum kCw    = GL_CW;
inline constexpr GLenum kCcw   = GL_CCW;

inline constexpr GLenum kCullFace          = GL_CULL_FACE;
inline constexpr GLenum kDepthTest         = GL_DEPTH_TEST;
inline constexpr GLenum kBlend             = GL_BLEND;
inline constexpr GLenum kScissorTest       = GL_SCISSOR_TEST;
inline constexpr GLenum kPolygonOffsetFill = GL_POLYGON_OFFSET_FILL;

inline constexpr GLenum kViewport               = GL_VIEWPORT;
inline constexpr GLenum kScissorBox             = GL_SCISSOR_BOX;
inline constexpr GLenum kUnpackAlignment        = GL_UNPACK_ALIGNMENT;
inline constexpr GLenum kPackAlignment          = GL_PACK_ALIGNMENT;
inline constexpr GLenum kMaxTextureSize         = GL_MAX_TEXTURE_SIZE;
inline constexpr GLenum kMaxSamples             = GL_MAX_SAMPLES;
inline constexpr GLenum kVendor                 = GL_VENDOR;
inline constexpr GLenum kRenderer               = GL_RENDERER;
inline constexpr GLenum kVersion                = GL_VERSION;
inline constexpr GLenum kExtensions             = GL_EXTENSIONS;
inline constexpr GLenum kNumExtensions          = GL_NUM_EXTENSIONS;
inline constexpr GLenum kShadingLanguageVersion = GL_SHADING_LANGUAGE_VERSION;

inline constexpr GLenum kByte            = GL_BYTE;
inline constexpr GLenum kUnsignedByte    = GL_UNSIGNED_BYTE;
inline constexpr GLenum kShort           = GL_SHORT;
inline constexpr GLenum kUnsignedShort   = GL_UNSIGNED_SHORT;
inline constexpr GLenum kInt             = GL_INT;
inline constexpr GLenum kUnsignedInt     = GL_UNSIGNED_INT;
inline constexpr GLenum kFloat           = GL_FLOAT;
inline constexpr GLenum kUnsignedInt24_8 = GL_UNSIGNED_INT_24_8;

inline constexpr GLenum kTexture2D            = GL_TEXTURE_2D;
inline constexpr GLenum kTexture2DArray       = GL_TEXTURE_2D_ARRAY;
inline constexpr GLenum kTexture0             = GL_TEXTURE0;
inline constexpr GLenum kTexture1             = GL_TEXTURE1;
inline constexpr GLenum kTexture2             = GL_TEXTURE2;
inline constexpr GLenum kTexture3             = GL_TEXTURE3;
inline constexpr GLenum kTexture4             = GL_TEXTURE4;
inline constexpr GLenum kTexture5             = GL_TEXTURE5;
inline constexpr GLenum kTexture6             = GL_TEXTURE6;
inline constexpr GLenum kTexture7             = GL_TEXTURE7;
inline constexpr GLenum kTexture8             = GL_TEXTURE8;
inline constexpr GLenum kTextureMagFilter     = GL_TEXTURE_MAG_FILTER;
inline constexpr GLenum kTextureMinFilter     = GL_TEXTURE_MIN_FILTER;
inline constexpr GLenum kTextureBaseLevel     = GL_TEXTURE_BASE_LEVEL;
inline constexpr GLenum kTextureMaxLevel      = GL_TEXTURE_MAX_LEVEL;
inline constexpr GLenum kTextureWrapS         = GL_TEXTURE_WRAP_S;
inline constexpr GLenum kTextureWrapT         = GL_TEXTURE_WRAP_T;
inline constexpr GLenum kNearest              = GL_NEAREST;
inline constexpr GLenum kLinear               = GL_LINEAR;
inline constexpr GLenum kNearestMipmapNearest = GL_NEAREST_MIPMAP_NEAREST;
inline constexpr GLenum kLinearMipmapNearest  = GL_LINEAR_MIPMAP_NEAREST;
inline constexpr GLenum kNearestMipmapLinear  = GL_NEAREST_MIPMAP_LINEAR;
inline constexpr GLenum kLinearMipmapLinear   = GL_LINEAR_MIPMAP_LINEAR;
inline constexpr GLenum kRepeat               = GL_REPEAT;
inline constexpr GLenum kMirroredRepeat       = GL_MIRRORED_REPEAT;
inline constexpr GLenum kClampToEdge          = GL_CLAMP_TO_EDGE;
inline constexpr GLenum kTextureCompareMode      = GL_TEXTURE_COMPARE_MODE;
inline constexpr GLenum kTextureCompareFunc      = GL_TEXTURE_COMPARE_FUNC;
inline constexpr GLenum kCompareRefToTexture     = GL_COMPARE_REF_TO_TEXTURE;
inline constexpr GLenum kTextureMaxAnisotropy    = 0x84FEu;
inline constexpr GLenum kMaxTextureMaxAnisotropy = 0x84FFu;

inline constexpr GLenum kRed              = GL_RED;
inline constexpr GLenum kRgb              = GL_RGB;
inline constexpr GLenum kRgba             = GL_RGBA;
inline constexpr GLenum kDepthComponent   = GL_DEPTH_COMPONENT;
inline constexpr GLenum kR8               = GL_R8;
inline constexpr GLenum kRgb8             = GL_RGB8;
inline constexpr GLenum kRgba16f          = GL_RGBA16F;
inline constexpr GLenum kRgba8            = GL_RGBA8;
inline constexpr GLenum kSrgb8Alpha8      = GL_SRGB8_ALPHA8;
inline constexpr GLenum kRgba32f          = GL_RGBA32F;
inline constexpr GLenum kDepthComponent24 = GL_DEPTH_COMPONENT24;
inline constexpr GLenum kDepthStencil     = GL_DEPTH_STENCIL;
inline constexpr GLenum kDepth24Stencil8  = GL_DEPTH24_STENCIL8;

inline constexpr GLenum kArrayBuffer        = GL_ARRAY_BUFFER;
inline constexpr GLenum kElementArrayBuffer = GL_ELEMENT_ARRAY_BUFFER;
inline constexpr GLenum kUniformBuffer      = GL_UNIFORM_BUFFER;
inline constexpr GLenum kStreamDraw         = GL_STREAM_DRAW;
inline constexpr GLenum kStaticDraw         = GL_STATIC_DRAW;
inline constexpr GLenum kDynamicDraw        = GL_DYNAMIC_DRAW;

inline constexpr GLenum kFragmentShader = GL_FRAGMENT_SHADER;
inline constexpr GLenum kVertexShader   = GL_VERTEX_SHADER;
inline constexpr GLenum kCompileStatus  = GL_COMPILE_STATUS;
inline constexpr GLenum kLinkStatus     = GL_LINK_STATUS;
inline constexpr GLenum kInfoLogLength  = GL_INFO_LOG_LENGTH;
inline constexpr GLuint kInvalidIndex   = GL_INVALID_INDEX;

inline constexpr GLenum kFramebuffer            = GL_FRAMEBUFFER;
inline constexpr GLenum kRenderbuffer           = GL_RENDERBUFFER;
inline constexpr GLenum kReadFramebuffer        = GL_READ_FRAMEBUFFER;
inline constexpr GLenum kDrawFramebuffer        = GL_DRAW_FRAMEBUFFER;
inline constexpr GLenum kFramebufferBinding     = GL_FRAMEBUFFER_BINDING;
inline constexpr GLenum kFramebufferComplete    = GL_FRAMEBUFFER_COMPLETE;
inline constexpr GLenum kColorAttachment0       = GL_COLOR_ATTACHMENT0;
inline constexpr GLenum kDepthAttachment        = GL_DEPTH_ATTACHMENT;
inline constexpr GLenum kDepthStencilAttachment = GL_DEPTH_STENCIL_ATTACHMENT;
#endif

/// Resolves all required GL 3.3 Core entry points via SDL_GL_GetProcAddress (no-op returning true on Emscripten).
/// Call only while a valid OpenGL context is current. On failure, records missing symbol names in `missing_out`.
bool load(std::string* missing_out = nullptr);
bool loaded() noexcept;
void reset() noexcept;

// Portable inline dispatchers: call ::gl* on Emscripten WebGL2, or loaded function pointers on desktop GL 3.3 Core.
#if defined(__EMSCRIPTEN__)
  #define ANTS_GL_CALL(name) ::gl##name
#else
  #define ANTS_GL_CALL(name) ::ants::gl::funcs().name
#endif

inline GLenum get_error() { return ANTS_GL_CALL(GetError)(); }
inline void get_integerv(GLenum pname, GLint* data) { ANTS_GL_CALL(GetIntegerv)(pname, data); }
inline void get_floatv(GLenum pname, GLfloat* data) { ANTS_GL_CALL(GetFloatv)(pname, data); }
inline const GLubyte* get_string(GLenum name) { return ANTS_GL_CALL(GetString)(name); }
inline void enable(GLenum cap) { ANTS_GL_CALL(Enable)(cap); }
inline void disable(GLenum cap) { ANTS_GL_CALL(Disable)(cap); }
inline void blend_func(GLenum sfactor, GLenum dfactor) { ANTS_GL_CALL(BlendFunc)(sfactor, dfactor); }
inline void blend_func_separate(GLenum src_rgb, GLenum dst_rgb, GLenum src_a, GLenum dst_a) { ANTS_GL_CALL(BlendFuncSeparate)(src_rgb, dst_rgb, src_a, dst_a); }
inline void blend_equation(GLenum mode) { ANTS_GL_CALL(BlendEquation)(mode); }
inline void depth_mask(GLboolean flag) { ANTS_GL_CALL(DepthMask)(flag); }
inline void depth_func(GLenum func) { ANTS_GL_CALL(DepthFunc)(func); }
inline void depth_range(GLfloat near_val, GLfloat far_val) {
#if defined(__EMSCRIPTEN__)
    ::glDepthRangef(near_val, far_val);
#else
    funcs().DepthRange(static_cast<GLdouble>(near_val), static_cast<GLdouble>(far_val));
#endif
}
inline void cull_face(GLenum mode) { ANTS_GL_CALL(CullFace)(mode); }
inline void front_face(GLenum mode) { ANTS_GL_CALL(FrontFace)(mode); }
inline void polygon_offset(GLfloat factor, GLfloat units) { ANTS_GL_CALL(PolygonOffset)(factor, units); }
inline void color_mask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { ANTS_GL_CALL(ColorMask)(r, g, b, a); }
inline void viewport(GLint x, GLint y, GLsizei w, GLsizei h) { ANTS_GL_CALL(Viewport)(x, y, w, h); }
inline void scissor(GLint x, GLint y, GLsizei w, GLsizei h) { ANTS_GL_CALL(Scissor)(x, y, w, h); }
inline void clear_color(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { ANTS_GL_CALL(ClearColor)(r, g, b, a); }
inline void clear_depth(GLfloat depth) {
#if defined(__EMSCRIPTEN__)
    ::glClearDepthf(depth);
#else
    funcs().ClearDepth(static_cast<GLdouble>(depth));
#endif
}
inline void clear(GLbitfield mask) { ANTS_GL_CALL(Clear)(mask); }

inline void gen_textures(GLsizei n, GLuint* textures) { ANTS_GL_CALL(GenTextures)(n, textures); }
inline void delete_textures(GLsizei n, const GLuint* textures) { ANTS_GL_CALL(DeleteTextures)(n, textures); }
inline void bind_texture(GLenum target, GLuint texture) { ANTS_GL_CALL(BindTexture)(target, texture); }
inline void active_texture(GLenum texture) { ANTS_GL_CALL(ActiveTexture)(texture); }
inline void tex_image_2d(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels) {
    ANTS_GL_CALL(TexImage2D)(target, level, internalformat, width, height, border, format, type, pixels);
}
inline void tex_sub_image_2d(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) {
    ANTS_GL_CALL(TexSubImage2D)(target, level, xoffset, yoffset, width, height, format, type, pixels);
}
inline void tex_image_3d(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void* pixels) {
    ANTS_GL_CALL(TexImage3D)(target, level, internalformat, width, height, depth, border, format, type, pixels);
}
inline void tex_sub_image_3d(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void* pixels) {
    ANTS_GL_CALL(TexSubImage3D)(target, level, xoffset, yoffset, zoffset, width, height, depth, format, type, pixels);
}
inline void tex_parameter_i(GLenum target, GLenum pname, GLint param) { ANTS_GL_CALL(TexParameteri)(target, pname, param); }
inline void tex_parameter_f(GLenum target, GLenum pname, GLfloat param) { ANTS_GL_CALL(TexParameterf)(target, pname, param); }
inline void generate_mipmap(GLenum target) { ANTS_GL_CALL(GenerateMipmap)(target); }

/// Queries cached hardware maximum anisotropic filtering level (`>= 1.0f`; `1.0f` when unsupported).
float max_anisotropy() noexcept;
/// Applies clamped anisotropic filtering to the currently bound texture on `target` when supported (no-op otherwise).
void apply_anisotropy(GLenum target, float desired_samples) noexcept;
inline void pixel_store_i(GLenum pname, GLint param) { ANTS_GL_CALL(PixelStorei)(pname, param); }

inline void gen_buffers(GLsizei n, GLuint* buffers) { ANTS_GL_CALL(GenBuffers)(n, buffers); }
inline void delete_buffers(GLsizei n, const GLuint* buffers) { ANTS_GL_CALL(DeleteBuffers)(n, buffers); }
inline void bind_buffer(GLenum target, GLuint buffer) { ANTS_GL_CALL(BindBuffer)(target, buffer); }
inline void buffer_data(GLenum target, GLsizeiptr size, const void* data, GLenum usage) { ANTS_GL_CALL(BufferData)(target, size, data, usage); }
inline void buffer_sub_data(GLenum target, GLintptr offset, GLsizeiptr size, const void* data) { ANTS_GL_CALL(BufferSubData)(target, offset, size, data); }
inline void bind_buffer_base(GLenum target, GLuint index, GLuint buffer) { ANTS_GL_CALL(BindBufferBase)(target, index, buffer); }

inline void gen_vertex_arrays(GLsizei n, GLuint* arrays) { ANTS_GL_CALL(GenVertexArrays)(n, arrays); }
inline void delete_vertex_arrays(GLsizei n, const GLuint* arrays) { ANTS_GL_CALL(DeleteVertexArrays)(n, arrays); }
inline void bind_vertex_array(GLuint array) { ANTS_GL_CALL(BindVertexArray)(array); }
inline void enable_vertex_attrib_array(GLuint index) { ANTS_GL_CALL(EnableVertexAttribArray)(index); }
inline void disable_vertex_attrib_array(GLuint index) { ANTS_GL_CALL(DisableVertexAttribArray)(index); }
inline void vertex_attrib_pointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer) {
    ANTS_GL_CALL(VertexAttribPointer)(index, size, type, normalized, stride, pointer);
}
inline void vertex_attrib_i_pointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer) {
    ANTS_GL_CALL(VertexAttribIPointer)(index, size, type, stride, pointer);
}
inline void vertex_attrib_divisor(GLuint index, GLuint divisor) { ANTS_GL_CALL(VertexAttribDivisor)(index, divisor); }

inline GLuint create_shader(GLenum type) { return ANTS_GL_CALL(CreateShader)(type); }
inline void delete_shader(GLuint shader) { ANTS_GL_CALL(DeleteShader)(shader); }
inline void shader_source(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length) {
    ANTS_GL_CALL(ShaderSource)(shader, count, string, length);
}
inline void compile_shader(GLuint shader) { ANTS_GL_CALL(CompileShader)(shader); }
inline void get_shader_iv(GLuint shader, GLenum pname, GLint* params) { ANTS_GL_CALL(GetShaderiv)(shader, pname, params); }
inline void get_shader_info_log(GLuint shader, GLsizei buf_size, GLsizei* length, GLchar* info_log) {
    ANTS_GL_CALL(GetShaderInfoLog)(shader, buf_size, length, info_log);
}
inline GLuint create_program() { return ANTS_GL_CALL(CreateProgram)(); }
inline void delete_program(GLuint program) { ANTS_GL_CALL(DeleteProgram)(program); }
inline void attach_shader(GLuint program, GLuint shader) { ANTS_GL_CALL(AttachShader)(program, shader); }
inline void link_program(GLuint program) { ANTS_GL_CALL(LinkProgram)(program); }
inline void get_program_iv(GLuint program, GLenum pname, GLint* params) { ANTS_GL_CALL(GetProgramiv)(program, pname, params); }
inline void get_program_info_log(GLuint program, GLsizei buf_size, GLsizei* length, GLchar* info_log) {
    ANTS_GL_CALL(GetProgramInfoLog)(program, buf_size, length, info_log);
}
inline void use_program(GLuint program) { ANTS_GL_CALL(UseProgram)(program); }
inline GLint get_uniform_location(GLuint program, const GLchar* name) { return ANTS_GL_CALL(GetUniformLocation)(program, name); }
inline GLuint get_uniform_block_index(GLuint program, const GLchar* name) { return ANTS_GL_CALL(GetUniformBlockIndex)(program, name); }
inline void uniform_block_binding(GLuint program, GLuint block_idx, GLuint binding) { ANTS_GL_CALL(UniformBlockBinding)(program, block_idx, binding); }
inline void uniform_1i(GLint loc, GLint v0) { ANTS_GL_CALL(Uniform1i)(loc, v0); }
inline void uniform_1f(GLint loc, GLfloat v0) { ANTS_GL_CALL(Uniform1f)(loc, v0); }
inline void uniform_2f(GLint loc, GLfloat v0, GLfloat v1) { ANTS_GL_CALL(Uniform2f)(loc, v0, v1); }
inline void uniform_3f(GLint loc, GLfloat v0, GLfloat v1, GLfloat v2) { ANTS_GL_CALL(Uniform3f)(loc, v0, v1, v2); }
inline void uniform_4f(GLint loc, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) { ANTS_GL_CALL(Uniform4f)(loc, v0, v1, v2, v3); }
inline void uniform_3fv(GLint loc, GLsizei count, const GLfloat* value) { ANTS_GL_CALL(Uniform3fv)(loc, count, value); }
inline void uniform_4fv(GLint loc, GLsizei count, const GLfloat* value) { ANTS_GL_CALL(Uniform4fv)(loc, count, value); }
inline void uniform_matrix_4fv(GLint loc, GLsizei count, GLboolean transpose, const GLfloat* value) {
    ANTS_GL_CALL(UniformMatrix4fv)(loc, count, transpose, value);
}

inline void draw_arrays(GLenum mode, GLint first, GLsizei count) { ANTS_GL_CALL(DrawArrays)(mode, first, count); }
inline void draw_elements(GLenum mode, GLsizei count, GLenum type, const void* indices) { ANTS_GL_CALL(DrawElements)(mode, count, type, indices); }
inline void draw_arrays_instanced(GLenum mode, GLint first, GLsizei count, GLsizei instance_count) {
    ANTS_GL_CALL(DrawArraysInstanced)(mode, first, count, instance_count);
}
inline void draw_elements_instanced(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instance_count) {
    ANTS_GL_CALL(DrawElementsInstanced)(mode, count, type, indices, instance_count);
}

inline void gen_framebuffers(GLsizei n, GLuint* fbos) { ANTS_GL_CALL(GenFramebuffers)(n, fbos); }
inline void delete_framebuffers(GLsizei n, const GLuint* fbos) { ANTS_GL_CALL(DeleteFramebuffers)(n, fbos); }
inline void bind_framebuffer(GLenum target, GLuint fbo) { ANTS_GL_CALL(BindFramebuffer)(target, fbo); }
inline void framebuffer_texture_2d(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    ANTS_GL_CALL(FramebufferTexture2D)(target, attachment, textarget, texture, level);
}
inline void framebuffer_texture_layer(GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer) {
    ANTS_GL_CALL(FramebufferTextureLayer)(target, attachment, texture, level, layer);
}
inline void framebuffer_renderbuffer(GLenum target, GLenum attachment, GLenum rb_target, GLuint rb) {
    ANTS_GL_CALL(FramebufferRenderbuffer)(target, attachment, rb_target, rb);
}
inline void draw_buffers(GLsizei n, const GLenum* bufs) { ANTS_GL_CALL(DrawBuffers)(n, bufs); }
inline void read_buffer(GLenum src) { ANTS_GL_CALL(ReadBuffer)(src); }
inline GLenum check_framebuffer_status(GLenum target) { return ANTS_GL_CALL(CheckFramebufferStatus)(target); }
inline void blit_framebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter) {
    ANTS_GL_CALL(BlitFramebuffer)(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
}
inline void gen_renderbuffers(GLsizei n, GLuint* rbos) { ANTS_GL_CALL(GenRenderbuffers)(n, rbos); }
inline void delete_renderbuffers(GLsizei n, const GLuint* rbos) { ANTS_GL_CALL(DeleteRenderbuffers)(n, rbos); }
inline void bind_renderbuffer(GLenum target, GLuint rbo) { ANTS_GL_CALL(BindRenderbuffer)(target, rbo); }
inline void renderbuffer_storage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height) {
    ANTS_GL_CALL(RenderbufferStorage)(target, internalformat, width, height);
}
inline void renderbuffer_storage_multisample(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height) {
    ANTS_GL_CALL(RenderbufferStorageMultisample)(target, samples, internalformat, width, height);
}
inline void read_pixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels) {
    ANTS_GL_CALL(ReadPixels)(x, y, width, height, format, type, pixels);
}

#if !defined(__EMSCRIPTEN__)
// Desktop timer queries (GL 3.3 core). Entry points are optional: check query_timer_supported() first.
inline constexpr GLenum kTimeElapsed          = 0x88BFu;
inline constexpr GLenum kQueryResultAvailable = 0x8867u;
inline constexpr GLenum kQueryResult          = 0x8866u;
inline bool query_timer_supported() noexcept {
    const Functions& f = funcs();
    return f.GenQueries && f.DeleteQueries && f.BeginQuery && f.EndQuery && f.GetQueryObjectuiv && f.GetQueryObjectui64v;
}
inline void gen_queries(GLsizei n, GLuint* ids) { funcs().GenQueries(n, ids); }
inline void delete_queries(GLsizei n, const GLuint* ids) { funcs().DeleteQueries(n, ids); }
inline void begin_query(GLenum target, GLuint id) { funcs().BeginQuery(target, id); }
inline void end_query(GLenum target) { funcs().EndQuery(target); }
inline void get_query_objectuiv(GLuint id, GLenum pname, GLuint* params) { funcs().GetQueryObjectuiv(id, pname, params); }
inline void get_query_objectui64v(GLuint id, GLenum pname, uint64_t* params) { funcs().GetQueryObjectui64v(id, pname, params); }

// Asynchronous pixel readback: bind a kPixelPackBuffer, read_pixels(..., offset 0), fence, poll later.
inline constexpr GLenum kPixelPackBuffer = 0x88EBu;
inline constexpr GLenum kStreamRead      = 0x88E1u;
inline bool async_readback_supported() noexcept {
    const Functions& f = funcs();
    return f.FenceSync && f.ClientWaitSync && f.DeleteSync && f.GetBufferSubData;
}
inline void* fence_sync() { return funcs().FenceSync(0x9117u /* GL_SYNC_GPU_COMMANDS_COMPLETE */, 0u); }
/// True once the GPU has passed the fence (never blocks).
inline bool fence_signaled(void* sync) {
    const GLenum r = funcs().ClientWaitSync(sync, 0u, 0u);
    return r == 0x911Au /* ALREADY_SIGNALED */ || r == 0x911Cu /* CONDITION_SATISFIED */;
}
inline void delete_sync(void* sync) { funcs().DeleteSync(sync); }
inline void get_buffer_sub_data(GLenum target, GLintptr offset, GLsizeiptr size, void* data) { funcs().GetBufferSubData(target, offset, size, data); }
#endif
inline void finish() { ANTS_GL_CALL(Finish)(); }
inline void flush() { ANTS_GL_CALL(Flush)(); }

#undef ANTS_GL_CALL

}  // namespace ants::gl
