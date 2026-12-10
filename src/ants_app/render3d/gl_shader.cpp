#include "ants_app/render3d/gl_shader.hpp"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <utility>

namespace ants::app::render3d {

namespace {

std::string format_numbered_source(const std::string& src) {
    std::ostringstream oss;
    size_t line_no = 1;
    size_t pos = 0;
    while (pos < src.size()) {
        size_t nl = src.find('\n', pos);
        if (nl == std::string::npos) nl = src.size();
        oss << "  " << line_no << ": " << src.substr(pos, nl - pos) << '\n';
        pos = nl < src.size() ? nl + 1 : src.size();
        ++line_no;
        if (line_no > 80 && src.size() > 3000) {
            oss << "  ... (source truncated)\n";
            break;
        }
    }
    return oss.str();
}

gl::GLuint compile_stage(const char* program_name,
                         ShaderStage stage,
                         const char* body,
                         const char* defines,
                         std::string* error_out) {
    const gl::GLenum gl_stage = (stage == ShaderStage::Vertex) ? gl::kVertexShader : gl::kFragmentShader;
    const char* stage_label = (stage == ShaderStage::Vertex) ? "vertex" : "fragment";

    const gl::GLuint shader = gl::create_shader(gl_stage);
    if (shader == 0u) {
        if (error_out != nullptr) {
            *error_out = std::string(program_name) + " (" + stage_label + "): glCreateShader returned 0";
        }
        return 0u;
    }

    const std::string full_src = preprocess_glsl(body, stage, use_glsl_es300(), defines);
    const gl::GLchar* src_ptr = full_src.c_str();
    const gl::GLint src_len = static_cast<gl::GLint>(full_src.size());
    gl::shader_source(shader, 1, &src_ptr, &src_len);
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
        if (error_out != nullptr) {
            *error_out = std::string(program_name) + " (" + stage_label + ") compile failed:\n" + log +
                         "\nSource:\n" + format_numbered_source(full_src);
        }
        gl::delete_shader(shader);
        return 0u;
    }
    return shader;
}

}  // namespace

std::string preprocess_glsl(const char* body, ShaderStage stage, bool es300, const char* defines) {
    std::string out;
    out.reserve(body != nullptr ? std::strlen(body) + 192u : 192u);
    if (es300) {
        out += "#version 300 es\n";
        if (stage == ShaderStage::Fragment) {
            out += "precision highp float;\n";
            out += "precision highp int;\n";
            out += "precision highp sampler2D;\n";
            out += "precision highp sampler2DArray;\n";
            out += "precision highp sampler2DShadow;\n";
        } else {
            out += "precision highp float;\n";
            out += "precision highp int;\n";
            out += "precision highp sampler2D;\n";
        }
        out += "#define ANTS_WEBGL 1\n";
    } else {
        out += "#version 330 core\n";
#if defined(__APPLE__) && !defined(__EMSCRIPTEN__)
        out += "#define ANTS_MACOS_GL 1\n";
#endif
    }
    if (defines != nullptr && defines[0] != '\0') {
        out += defines;
        if (out.back() != '\n') out.push_back('\n');
    }
    if (body != nullptr) {
        // Strip accidental leading #version line from shared shader body if present.
        const char* p = body;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (std::strncmp(p, "#version", 8) == 0) {
            while (*p != '\0' && *p != '\n') ++p;
            if (*p == '\n') ++p;
            out += p;
        } else {
            out += body;
        }
    }
    return out;
}

GlShaderProgram::~GlShaderProgram() {
    destroy();
}

GlShaderProgram::GlShaderProgram(GlShaderProgram&& other) noexcept
    : program_(other.program_),
      uniform_cache_(std::move(other.uniform_cache_)),
      uniform_cache_count_(other.uniform_cache_count_),
      uniform_gl_queries_(other.uniform_gl_queries_) {
    other.program_ = 0u;
    other.uniform_cache_count_ = 0u;
    other.uniform_gl_queries_ = 0u;
}

GlShaderProgram& GlShaderProgram::operator=(GlShaderProgram&& other) noexcept {
    if (this != &other) {
        destroy();
        program_ = other.program_;
        uniform_cache_ = std::move(other.uniform_cache_);
        uniform_cache_count_ = other.uniform_cache_count_;
        uniform_gl_queries_ = other.uniform_gl_queries_;
        other.program_ = 0u;
        other.uniform_cache_count_ = 0u;
        other.uniform_gl_queries_ = 0u;
    }
    return *this;
}

bool GlShaderProgram::compile(const char* name,
                              const char* vs_body,
                              const char* fs_body,
                              std::string* error_out,
                              const char* defines) {
    destroy();
    const char* safe_name = (name != nullptr && name[0] != '\0') ? name : "shader";
    if (!gl::loaded()) {
        if (error_out != nullptr) *error_out = std::string(safe_name) + ": GL functions not loaded";
        return false;
    }

    const gl::GLuint vs = compile_stage(safe_name, ShaderStage::Vertex, vs_body, defines, error_out);
    if (vs == 0u) return false;
    const gl::GLuint fs = compile_stage(safe_name, ShaderStage::Fragment, fs_body, defines, error_out);
    if (fs == 0u) {
        gl::delete_shader(vs);
        return false;
    }

    const gl::GLuint prog = gl::create_program();
    if (prog == 0u) {
        gl::delete_shader(vs);
        gl::delete_shader(fs);
        if (error_out != nullptr) *error_out = std::string(safe_name) + ": glCreateProgram returned 0";
        return false;
    }

    gl::attach_shader(prog, vs);
    gl::attach_shader(prog, fs);
    gl::link_program(prog);
    gl::delete_shader(vs);
    gl::delete_shader(fs);

    gl::GLint linked = 0;
    gl::get_program_iv(prog, gl::kLinkStatus, &linked);
    if (linked == 0) {
        gl::GLint log_len = 0;
        gl::get_program_iv(prog, gl::kInfoLogLength, &log_len);
        std::string log(static_cast<size_t>(std::max<gl::GLint>(1, log_len)), '\0');
        gl::GLsizei written = 0;
        gl::get_program_info_log(prog, static_cast<gl::GLsizei>(log.size()), &written, log.data());
        log.resize(static_cast<size_t>(std::max<gl::GLsizei>(0, written)));
        if (error_out != nullptr) {
            *error_out = std::string(safe_name) + " link failed:\n" + log;
        }
        gl::delete_program(prog);
        return false;
    }

    program_ = prog;
    uniform_cache_.clear();
    uniform_cache_count_ = 0u;
    uniform_gl_queries_ = 0u;
    return true;
}

void GlShaderProgram::destroy() noexcept {
    if (program_ != 0u && gl::loaded()) {
        gl::delete_program(program_);
    }
    program_ = 0u;
    uniform_cache_.clear();
    uniform_cache_count_ = 0u;
    uniform_gl_queries_ = 0u;
}

void GlShaderProgram::use() const noexcept {
    if (program_ != 0u) gl::use_program(program_);
}

void GlShaderProgram::rehash_uniform_cache(size_t new_cap) const {
    std::vector<UniformSlot> next(new_cap);
    const size_t mask = new_cap - 1u;
    for (UniformSlot& slot : uniform_cache_) {
        if (!slot.occupied) continue;
        size_t idx = static_cast<size_t>(slot.hash) & mask;
        while (next[idx].occupied) {
            idx = (idx + 1u) & mask;
        }
        next[idx] = std::move(slot);
    }
    uniform_cache_.swap(next);
}

gl::GLint GlShaderProgram::uniform_loc(const char* name) const {
    if (program_ == 0u || name == nullptr || name[0] == '\0') return -1;
    uint64_t h = 14695981039346656037ull;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(name); *p != 0u; ++p) {
        h ^= static_cast<uint64_t>(*p);
        h *= 1099511628211ull;
    }
    if (!uniform_cache_.empty()) {
        const size_t mask = uniform_cache_.size() - 1u;
        size_t idx = static_cast<size_t>(h) & mask;
        while (uniform_cache_[idx].occupied) {
            if (uniform_cache_[idx].hash == h && std::strcmp(uniform_cache_[idx].name.c_str(), name) == 0) {
                return uniform_cache_[idx].loc;
            }
            idx = (idx + 1u) & mask;
        }
    }
    if (uniform_cache_.empty()) {
        rehash_uniform_cache(64u);
    } else if ((uniform_cache_count_ + 1u) * 2u > uniform_cache_.size()) {
        rehash_uniform_cache(uniform_cache_.size() * 2u);
    }
    const gl::GLint loc = gl::get_uniform_location(program_, name);
    ++uniform_gl_queries_;
    const size_t mask = uniform_cache_.size() - 1u;
    size_t idx = static_cast<size_t>(h) & mask;
    while (uniform_cache_[idx].occupied) {
        idx = (idx + 1u) & mask;
    }
    uniform_cache_[idx].hash = h;
    uniform_cache_[idx].name = name;
    uniform_cache_[idx].loc = loc;
    uniform_cache_[idx].occupied = true;
    ++uniform_cache_count_;
    return loc;
}

bool GlShaderProgram::bind_uniform_block(const char* block_name, gl::GLuint binding_point) const {
    if (program_ == 0u || block_name == nullptr) return false;
    const gl::GLuint idx = gl::get_uniform_block_index(program_, block_name);
    if (idx == gl::kInvalidIndex) return false;
    gl::uniform_block_binding(program_, idx, binding_point);
    return true;
}

void GlShaderProgram::set_int(const char* name, gl::GLint v) const {
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_1i(loc, v);
}

void GlShaderProgram::set_float(const char* name, float v) const {
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_1f(loc, v);
}

void GlShaderProgram::set_vec2(const char* name, float x, float y) const {
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_2f(loc, x, y);
}

void GlShaderProgram::set_vec3(const char* name, float x, float y, float z) const {
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_3f(loc, x, y, z);
}

void GlShaderProgram::set_vec3(const char* name, const float* xyz) const {
    if (xyz == nullptr) return;
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_3f(loc, xyz[0], xyz[1], xyz[2]);
}

void GlShaderProgram::set_vec4(const char* name, float x, float y, float z, float w) const {
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_4f(loc, x, y, z, w);
}

void GlShaderProgram::set_vec4(const char* name, const float* xyzw) const {
    if (xyzw == nullptr) return;
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_4f(loc, xyzw[0], xyzw[1], xyzw[2], xyzw[3]);
}

void GlShaderProgram::set_vec3_array(const char* name, gl::GLsizei count, const float* data) const {
    if (data == nullptr || count <= 0) return;
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_3fv(loc, count, data);
}

void GlShaderProgram::set_vec4_array(const char* name, gl::GLsizei count, const float* data) const {
    if (data == nullptr || count <= 0) return;
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_4fv(loc, count, data);
}

void GlShaderProgram::set_mat4(const char* name, const float* m16) const {
    if (m16 == nullptr) return;
    const gl::GLint loc = uniform_loc(name);
    if (loc >= 0) gl::uniform_matrix_4fv(loc, 1, gl::kFalse, m16);
}

GlUniformBuffer::~GlUniformBuffer() {
    destroy();
}

GlUniformBuffer::GlUniformBuffer(GlUniformBuffer&& other) noexcept
    : buffer_(other.buffer_), size_bytes_(other.size_bytes_) {
    other.buffer_ = 0u;
    other.size_bytes_ = 0u;
}

GlUniformBuffer& GlUniformBuffer::operator=(GlUniformBuffer&& other) noexcept {
    if (this != &other) {
        destroy();
        buffer_ = other.buffer_;
        size_bytes_ = other.size_bytes_;
        other.buffer_ = 0u;
        other.size_bytes_ = 0u;
    }
    return *this;
}

bool GlUniformBuffer::create(size_t size_bytes, const void* initial_data, gl::GLenum usage) {
    destroy();
    if (!gl::loaded() || size_bytes == 0u) return false;
    gl::gen_buffers(1, &buffer_);
    if (buffer_ == 0u) return false;
    gl::bind_buffer(gl::kUniformBuffer, buffer_);
    gl::buffer_data(gl::kUniformBuffer, static_cast<gl::GLsizeiptr>(size_bytes), initial_data, usage);
    gl::bind_buffer(gl::kUniformBuffer, 0u);
    size_bytes_ = size_bytes;
    return true;
}

void GlUniformBuffer::upload(const void* data, size_t size_bytes, size_t offset_bytes) const {
    if (buffer_ == 0u || data == nullptr || size_bytes == 0u || offset_bytes + size_bytes > size_bytes_) return;
    gl::bind_buffer(gl::kUniformBuffer, buffer_);
    gl::buffer_sub_data(gl::kUniformBuffer, static_cast<gl::GLintptr>(offset_bytes),
                        static_cast<gl::GLsizeiptr>(size_bytes), data);
    gl::bind_buffer(gl::kUniformBuffer, 0u);
}

void GlUniformBuffer::bind_base(gl::GLuint binding_point) const noexcept {
    if (buffer_ != 0u) gl::bind_buffer_base(gl::kUniformBuffer, binding_point, buffer_);
}

void GlUniformBuffer::destroy() noexcept {
    if (buffer_ != 0u && gl::loaded()) {
        gl::delete_buffers(1, &buffer_);
    }
    buffer_ = 0u;
    size_bytes_ = 0u;
}

}  // namespace ants::app::render3d
