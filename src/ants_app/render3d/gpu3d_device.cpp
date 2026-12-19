// Epic #339 Stage 2 Milestone B: SDL_GPU 3D RHI (see include/ants_app/render3d/gpu3d_device.hpp).

#include "ants_app/render3d/gpu3d_device.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ants::app::render3d::gpu {

namespace {

#include "gpu3d_shaders.inc"

struct ShaderEntry {
    const uint8_t* dxil;
    size_t dxil_size;
    const uint8_t* spirv;
    size_t spirv_size;
    const uint8_t* msl;
    size_t msl_size;  // includes the trailing NUL written by the generator
    const char* entry;
    SDL_GPUShaderStage stage;
    uint32_t num_samplers;
    uint32_t num_uniform_buffers;
};

#define ANTS_GPU3D_SHADER(stem, entry_name, stage_v, samplers, uniforms)                                  \
    ShaderEntry {                                                                                         \
        kGpu3d##stem##Dxil, sizeof(kGpu3d##stem##Dxil), kGpu3d##stem##Spirv, sizeof(kGpu3d##stem##Spirv),  \
            kGpu3d##stem##Msl, sizeof(kGpu3d##stem##Msl), entry_name, stage_v, samplers, uniforms          \
    }

constexpr SDL_GPUShaderStage kVs = SDL_GPU_SHADERSTAGE_VERTEX;
constexpr SDL_GPUShaderStage kPs = SDL_GPU_SHADERSTAGE_FRAGMENT;

// Order matches Gpu3DShaderId. Sampler / uniform counts mirror the HLSL declarations each entry uses.
const ShaderEntry kShaders[kGpu3DShaderCount] = {
    ANTS_GPU3D_SHADER(TerrainVs, "vs_terrain", kVs, 2u, 1u),
    ANTS_GPU3D_SHADER(TerrainShadowVs, "vs_terrain_shadow", kVs, 2u, 1u),
    ANTS_GPU3D_SHADER(TerrainPs, "ps_terrain", kPs, 7u, 1u),
    ANTS_GPU3D_SHADER(ModelVs, "vs_model", kVs, 1u, 1u),
    ANTS_GPU3D_SHADER(ModelShadowVs, "vs_model_shadow", kVs, 1u, 1u),
    ANTS_GPU3D_SHADER(ModelPs, "ps_model", kPs, 6u, 1u),
    ANTS_GPU3D_SHADER(DepthOnlyPs, "ps_depth_only", kPs, 0u, 0u),
    ANTS_GPU3D_SHADER(WaterVs, "vs_water", kVs, 0u, 1u),
    ANTS_GPU3D_SHADER(WaterPs, "ps_water", kPs, 3u, 1u),
    ANTS_GPU3D_SHADER(BillboardVs, "vs_billboard", kVs, 0u, 1u),
    ANTS_GPU3D_SHADER(BillboardPs, "ps_billboard", kPs, 0u, 1u),
    ANTS_GPU3D_SHADER(DiscVs, "vs_disc", kVs, 0u, 1u),
    ANTS_GPU3D_SHADER(DiscPs, "ps_disc", kPs, 0u, 1u),
    ANTS_GPU3D_SHADER(BeamVs, "vs_beam", kVs, 0u, 1u),
    ANTS_GPU3D_SHADER(BeamPs, "ps_beam", kPs, 0u, 0u),
    ANTS_GPU3D_SHADER(FullscreenVs, "vs_fullscreen", kVs, 0u, 0u),
    ANTS_GPU3D_SHADER(CompositeEasuPs, "ps_composite_easu", kPs, 1u, 1u),
    ANTS_GPU3D_SHADER(CompositeBlitPs, "ps_composite_blit", kPs, 1u, 1u),
    ANTS_GPU3D_SHADER(SkyPs, "ps_sky", kPs, 1u, 1u),
};

#undef ANTS_GPU3D_SHADER

SDL_GPUColorTargetBlendState blend_state(GpuBlend mode) noexcept {
    SDL_GPUColorTargetBlendState st{};
    st.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B |
                          SDL_GPU_COLORCOMPONENT_A;
    st.enable_color_write_mask = true;
    if (mode == GpuBlend::Opaque) {
        st.enable_blend = false;
        return st;
    }
    st.enable_blend = true;
    st.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    st.dst_color_blendfactor =
        mode == GpuBlend::Alpha ? SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE;
    st.color_blend_op = SDL_GPU_BLENDOP_ADD;
    st.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    st.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    st.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    return st;
}

Vec3f v3_sub(const Vec3f& a, const Vec3f& b) noexcept { return Vec3f{a.x - b.x, a.y - b.y, a.z - b.z}; }
float v3_dot(const Vec3f& a, const Vec3f& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3f v3_cross(const Vec3f& a, const Vec3f& b) noexcept {
    return Vec3f{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3f v3_norm(const Vec3f& a) noexcept {
    const float len = std::sqrt(v3_dot(a, a));
    if (len <= 1e-12f) return Vec3f{0.0f, 1.0f, 0.0f};
    return Vec3f{a.x / len, a.y / len, a.z / len};
}

}  // namespace

// ------------------------------------------------------------------------------------------------
// Shader catalogue
// ------------------------------------------------------------------------------------------------
Gpu3DShaderBlob select_gpu3d_shader(Gpu3DShaderId id, SDL_GPUShaderFormat supported) noexcept {
    Gpu3DShaderBlob blob{};
    const size_t idx = static_cast<size_t>(id);
    if (idx >= kGpu3DShaderCount) return blob;
    const ShaderEntry& e = kShaders[idx];
    blob.stage = e.stage;
    blob.entry = e.entry;
    blob.num_samplers = e.num_samplers;
    blob.num_uniform_buffers = e.num_uniform_buffers;
    if ((supported & SDL_GPU_SHADERFORMAT_DXIL) != 0u) {
        blob.format = SDL_GPU_SHADERFORMAT_DXIL;
        blob.code = e.dxil;
        blob.size = e.dxil_size;
    } else if ((supported & SDL_GPU_SHADERFORMAT_SPIRV) != 0u) {
        blob.format = SDL_GPU_SHADERFORMAT_SPIRV;
        blob.code = e.spirv;
        blob.size = e.spirv_size;
    } else if ((supported & SDL_GPU_SHADERFORMAT_MSL) != 0u) {
        blob.format = SDL_GPU_SHADERFORMAT_MSL;
        blob.code = e.msl;
        blob.size = e.msl_size - 1u;  // MSL source length without the trailing NUL
    }
    return blob;
}

const char* gpu3d_shader_entry(Gpu3DShaderId id) noexcept {
    const size_t idx = static_cast<size_t>(id);
    return idx < kGpu3DShaderCount ? kShaders[idx].entry : "";
}

// ------------------------------------------------------------------------------------------------
// Pure helpers
// ------------------------------------------------------------------------------------------------
Mat4f gl_clip_to_gpu_clip(const Mat4f& gl) noexcept {
    Mat4f out = gl;
    for (size_t col = 0; col < 4u; ++col) {
        out[col * 4u + 2u] = 0.5f * gl[col * 4u + 2u] + 0.5f * gl[col * 4u + 3u];
    }
    return out;
}

Mat4f mat4_identity() noexcept {
    Mat4f m{};
    m[0] = 1.0f;
    m[5] = 1.0f;
    m[10] = 1.0f;
    m[15] = 1.0f;
    return m;
}

Mat4f mat4_mul(const Mat4f& a, const Mat4f& b) noexcept {
    Mat4f r{};
    for (size_t col = 0; col < 4u; ++col) {
        for (size_t row = 0; row < 4u; ++row) {
            float s = 0.0f;
            for (size_t k = 0; k < 4u; ++k) s += a[k * 4u + row] * b[col * 4u + k];
            r[col * 4u + row] = s;
        }
    }
    return r;
}

Mat4f mat4_look_at(const Vec3f& eye, const Vec3f& target, const Vec3f& up) noexcept {
    const Vec3f f = v3_norm(v3_sub(target, eye));
    Vec3f s = v3_cross(f, up);
    if (v3_dot(s, s) < 1e-10f) s = v3_cross(f, Vec3f{0.0f, 0.0f, 1.0f});
    s = v3_norm(s);
    const Vec3f u = v3_cross(s, f);
    Mat4f m = mat4_identity();
    m[0] = s.x;
    m[4] = s.y;
    m[8] = s.z;
    m[1] = u.x;
    m[5] = u.y;
    m[9] = u.z;
    m[2] = -f.x;
    m[6] = -f.y;
    m[10] = -f.z;
    m[12] = -v3_dot(s, eye);
    m[13] = -v3_dot(u, eye);
    m[14] = v3_dot(f, eye);
    return m;
}

Mat4f mat4_ortho_gpu(float left, float right, float bottom, float top, float near_z, float far_z) noexcept {
    Mat4f m{};
    const float rl = right - left;
    const float tb = top - bottom;
    const float fn = far_z - near_z;
    if (std::fabs(rl) < 1e-12f || std::fabs(tb) < 1e-12f || std::fabs(fn) < 1e-12f) return mat4_identity();
    m[0] = 2.0f / rl;
    m[5] = 2.0f / tb;
    m[10] = -1.0f / fn;
    m[12] = -(right + left) / rl;
    m[13] = -(top + bottom) / tb;
    m[14] = -near_z / fn;
    m[15] = 1.0f;
    return m;
}

Mat4f mat4_perspective_gpu(float fovy_rad, float aspect, float near_z, float far_z) noexcept {
    Mat4f m{};
    const float t = std::tan(fovy_rad * 0.5f);
    if (t <= 1e-12f || aspect <= 1e-12f || far_z <= near_z) return mat4_identity();
    m[0] = 1.0f / (aspect * t);
    m[5] = 1.0f / t;
    m[10] = far_z / (near_z - far_z);
    m[11] = -1.0f;
    m[14] = (near_z * far_z) / (near_z - far_z);
    return m;
}

Mat4f directional_light_view_proj(const Vec3f& dir_to_light, const Vec3f& center, float radius) noexcept {
    const float r = std::max(radius, 1e-3f);
    const Vec3f d = v3_norm(dir_to_light);
    const Vec3f eye{center.x + d.x * r * 2.0f, center.y + d.y * r * 2.0f, center.z + d.z * r * 2.0f};
    const Vec3f up = std::fabs(d.y) > 0.99f ? Vec3f{0.0f, 0.0f, -1.0f} : Vec3f{0.0f, 1.0f, 0.0f};
    const Mat4f view = mat4_look_at(eye, center, up);
    const Mat4f proj = mat4_ortho_gpu(-r, r, -r, r, r * 0.5f, r * 3.5f);
    return mat4_mul(proj, view);
}

Vec4f mat4_transform(const Mat4f& m, float x, float y, float z) noexcept {
    return Vec4f{m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13],
                 m[2] * x + m[6] * y + m[10] * z + m[14], m[3] * x + m[7] * y + m[11] * z + m[15]};
}

RenderScalePlan plan_render_scale(int32_t out_w, int32_t out_h, float scale) noexcept {
    RenderScalePlan plan{};
    const int32_t w = std::max(out_w, 1);
    const int32_t h = std::max(out_h, 1);
    float s = std::isfinite(scale) ? scale : 1.0f;
    s = std::clamp(s, 0.5f, 1.0f);
    plan.scale = s;
    plan.render_w = std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(w) * static_cast<double>(s))));
    plan.render_h = std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(h) * static_cast<double>(s))));
    plan.render_w = std::min(plan.render_w, w);
    plan.render_h = std::min(plan.render_h, h);
    plan.upscale = plan.render_w < w || plan.render_h < h;
    return plan;
}

uint16_t encode_height_unorm16(float h01) noexcept {
    if (!(h01 > 0.0f)) return 0u;  // also catches NaN
    if (h01 >= 1.0f) return 65535u;
    return static_cast<uint16_t>(std::lround(static_cast<double>(h01) * 65535.0));
}

SDL_GPUTextureFormat choose_depth_format(bool d32_supported, bool d24_supported) noexcept {
    if (d32_supported) return SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    if (d24_supported) return SDL_GPU_TEXTUREFORMAT_D24_UNORM;
    return SDL_GPU_TEXTUREFORMAT_D16_UNORM;
}

uint32_t texel_bytes(SDL_GPUTextureFormat format) noexcept {
    switch (format) {
        case SDL_GPU_TEXTUREFORMAT_R8_UNORM:
            return 1u;
        case SDL_GPU_TEXTUREFORMAT_R16_UNORM:
        case SDL_GPU_TEXTUREFORMAT_R16_FLOAT:
        case SDL_GPU_TEXTUREFORMAT_D16_UNORM:
            return 2u;
        case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
        case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB:
        case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
        case SDL_GPU_TEXTUREFORMAT_R32_FLOAT:
        case SDL_GPU_TEXTUREFORMAT_D32_FLOAT:
        case SDL_GPU_TEXTUREFORMAT_D24_UNORM:
            return 4u;
        case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT:
            return 8u;
        case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT:
            return 16u;
        default:
            return 0u;
    }
}

// ------------------------------------------------------------------------------------------------
// RAII wrappers
// ------------------------------------------------------------------------------------------------
GpuBuffer& GpuBuffer::operator=(GpuBuffer&& o) noexcept {
    if (this != &o) {
        reset();
        dev_ = o.dev_;
        buf_ = o.buf_;
        size_ = o.size_;
        usage_ = o.usage_;
        o.dev_ = nullptr;
        o.buf_ = nullptr;
        o.size_ = 0u;
        o.usage_ = 0u;
    }
    return *this;
}

void GpuBuffer::reset() noexcept {
    if (dev_ != nullptr && buf_ != nullptr) SDL_ReleaseGPUBuffer(dev_, buf_);
    buf_ = nullptr;
    dev_ = nullptr;
    size_ = 0u;
}

GpuTexture& GpuTexture::operator=(GpuTexture&& o) noexcept {
    if (this != &o) {
        reset();
        dev_ = o.dev_;
        tex_ = o.tex_;
        w_ = o.w_;
        h_ = o.h_;
        layers_ = o.layers_;
        format_ = o.format_;
        type_ = o.type_;
        o.dev_ = nullptr;
        o.tex_ = nullptr;
        o.w_ = 0u;
        o.h_ = 0u;
        o.layers_ = 0u;
    }
    return *this;
}

void GpuTexture::reset() noexcept {
    if (dev_ != nullptr && tex_ != nullptr) SDL_ReleaseGPUTexture(dev_, tex_);
    tex_ = nullptr;
    dev_ = nullptr;
    w_ = 0u;
    h_ = 0u;
    layers_ = 0u;
}

GpuSampler& GpuSampler::operator=(GpuSampler&& o) noexcept {
    if (this != &o) {
        reset();
        dev_ = o.dev_;
        s_ = o.s_;
        o.dev_ = nullptr;
        o.s_ = nullptr;
    }
    return *this;
}

void GpuSampler::reset() noexcept {
    if (dev_ != nullptr && s_ != nullptr) SDL_ReleaseGPUSampler(dev_, s_);
    s_ = nullptr;
    dev_ = nullptr;
}

GpuPipeline& GpuPipeline::operator=(GpuPipeline&& o) noexcept {
    if (this != &o) {
        reset();
        dev_ = o.dev_;
        p_ = o.p_;
        o.dev_ = nullptr;
        o.p_ = nullptr;
    }
    return *this;
}

void GpuPipeline::reset() noexcept {
    if (dev_ != nullptr && p_ != nullptr) SDL_ReleaseGPUGraphicsPipeline(dev_, p_);
    p_ = nullptr;
    dev_ = nullptr;
}

// ------------------------------------------------------------------------------------------------
// Device
// ------------------------------------------------------------------------------------------------
Gpu3DDevice::~Gpu3DDevice() {
    shutdown();
}

bool Gpu3DDevice::attach(SDL_GPUDevice* shared_device) {
    shutdown();
    if (shared_device == nullptr) {
        last_error_ = "Gpu3DDevice::attach called with a null SDL_GPUDevice";
        return false;
    }
    device_ = shared_device;
    owned_ = false;
    return finish_init();
}

bool Gpu3DDevice::create_headless(const char* preferred_driver, bool debug_mode) {
    shutdown();
    device_ = SDL_CreateGPUDevice(gpu3d_supported_shader_formats(), debug_mode, preferred_driver);
    if (device_ == nullptr) {
        last_error_ = std::string("SDL_CreateGPUDevice failed: ") + SDL_GetError();
        return false;
    }
    owned_ = true;
    return finish_init();
}

bool Gpu3DDevice::finish_init() {
    const char* drv = SDL_GetGPUDeviceDriver(device_);
    driver_name_ = drv != nullptr ? std::string(drv) : std::string("unknown");
    const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device_);
    const Gpu3DShaderBlob probe = select_gpu3d_shader(Gpu3DShaderId::FullscreenVs, formats);
    if (!probe.valid()) {
        last_error_ = "SDL_GPU device supports none of DXIL, SPIR-V or MSL";
        shutdown();
        return false;
    }
    shader_format_ = probe.format;
    const SDL_GPUTextureUsageFlags depth_usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    depth_format_ = choose_depth_format(
        supports_texture(SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D, depth_usage),
        supports_texture(SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTURETYPE_2D, depth_usage));
    last_error_.clear();
    return true;
}

void Gpu3DDevice::shutdown() {
    if (device_ != nullptr && owned_) {
        SDL_WaitForGPUIdle(device_);
        SDL_DestroyGPUDevice(device_);
    }
    device_ = nullptr;
    owned_ = false;
    driver_name_.clear();
    shader_format_ = 0;
    depth_format_ = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
}

bool Gpu3DDevice::supports_texture(SDL_GPUTextureFormat format, SDL_GPUTextureType type,
                                   SDL_GPUTextureUsageFlags usage) const {
    return device_ != nullptr && SDL_GPUTextureSupportsFormat(device_, format, type, usage);
}

void Gpu3DDevice::wait_idle() const {
    if (device_ != nullptr) SDL_WaitForGPUIdle(device_);
}

GpuBuffer Gpu3DDevice::create_buffer(SDL_GPUBufferUsageFlags usage, uint32_t size, const char* name) {
    if (device_ == nullptr || size == 0u) return GpuBuffer{};
    SDL_GPUBufferCreateInfo info{};
    info.usage = usage;
    info.size = size;
    SDL_GPUBuffer* buf = SDL_CreateGPUBuffer(device_, &info);
    if (buf == nullptr) {
        last_error_ = std::string("SDL_CreateGPUBuffer failed: ") + SDL_GetError();
        return GpuBuffer{};
    }
    if (name != nullptr) SDL_SetGPUBufferName(device_, buf, name);
    return GpuBuffer{device_, buf, size, usage};
}

GpuTexture Gpu3DDevice::create_texture(const Gpu3DTextureDesc& desc) {
    if (device_ == nullptr || desc.width == 0u || desc.height == 0u || desc.layers == 0u) return GpuTexture{};
    SDL_GPUTextureCreateInfo info{};
    info.type = desc.type;
    info.format = desc.format;
    info.usage = desc.usage;
    info.width = desc.width;
    info.height = desc.height;
    info.layer_count_or_depth = desc.layers;
    info.num_levels = desc.levels;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* tex = SDL_CreateGPUTexture(device_, &info);
    if (tex == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTexture failed: ") + SDL_GetError();
        return GpuTexture{};
    }
    if (desc.name != nullptr) SDL_SetGPUTextureName(device_, tex, desc.name);
    return GpuTexture{device_, tex, desc};
}

GpuTexture Gpu3DDevice::create_depth_target(uint32_t w, uint32_t h, bool sampleable, const char* name) {
    Gpu3DTextureDesc desc{};
    desc.type = SDL_GPU_TEXTURETYPE_2D;
    desc.format = depth_format_;
    desc.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | (sampleable ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0u);
    desc.width = w;
    desc.height = h;
    desc.layers = 1u;
    desc.name = name;
    return create_texture(desc);
}

GpuSampler Gpu3DDevice::create_sampler(GpuSamplerKind kind) {
    if (device_ == nullptr) return GpuSampler{};
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = SDL_GPU_FILTER_LINEAR;
    info.mag_filter = SDL_GPU_FILTER_LINEAR;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.min_lod = 0.0f;
    info.max_lod = 1000.0f;
    switch (kind) {
        case GpuSamplerKind::PointClamp:
            info.min_filter = SDL_GPU_FILTER_NEAREST;
            info.mag_filter = SDL_GPU_FILTER_NEAREST;
            break;
        case GpuSamplerKind::LinearClamp:
            break;
        case GpuSamplerKind::LinearRepeat:
            info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
            info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
            info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
            info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
            break;
        case GpuSamplerKind::ShadowCompare:
            info.enable_compare = true;
            info.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            break;
    }
    SDL_GPUSampler* s = SDL_CreateGPUSampler(device_, &info);
    if (s == nullptr) {
        last_error_ = std::string("SDL_CreateGPUSampler failed: ") + SDL_GetError();
        return GpuSampler{};
    }
    return GpuSampler{device_, s};
}

GpuPipeline Gpu3DDevice::create_pipeline(const Gpu3DPipelineDesc& desc) {
    if (device_ == nullptr) return GpuPipeline{};
    const Gpu3DShaderBlob vs_blob = select_gpu3d_shader(desc.vs, shader_format_);
    const Gpu3DShaderBlob ps_blob = select_gpu3d_shader(desc.ps, shader_format_);
    if (!vs_blob.valid() || !ps_blob.valid() || vs_blob.stage != SDL_GPU_SHADERSTAGE_VERTEX ||
        ps_blob.stage != SDL_GPU_SHADERSTAGE_FRAGMENT) {
        last_error_ = "Gpu3DDevice::create_pipeline: invalid vertex / fragment shader pairing";
        return GpuPipeline{};
    }
    auto make_shader = [&](const Gpu3DShaderBlob& blob) -> SDL_GPUShader* {
        SDL_GPUShaderCreateInfo info{};
        info.code = blob.code;
        info.code_size = blob.size;
        info.entrypoint = blob.entry;
        info.format = blob.format;
        info.stage = blob.stage;
        info.num_samplers = blob.num_samplers;
        info.num_uniform_buffers = blob.num_uniform_buffers;
        return SDL_CreateGPUShader(device_, &info);
    };
    SDL_GPUShader* vs = make_shader(vs_blob);
    if (vs == nullptr) {
        last_error_ = std::string("SDL_CreateGPUShader(") + vs_blob.entry + ") failed: " + SDL_GetError();
        return GpuPipeline{};
    }
    SDL_GPUShader* ps = make_shader(ps_blob);
    if (ps == nullptr) {
        last_error_ = std::string("SDL_CreateGPUShader(") + ps_blob.entry + ") failed: " + SDL_GetError();
        SDL_ReleaseGPUShader(device_, vs);
        return GpuPipeline{};
    }

    SDL_GPUColorTargetDescription color_desc{};
    color_desc.format = desc.color_format;
    color_desc.blend_state = blend_state(desc.blend);

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = ps;
    info.vertex_input_state.vertex_buffer_descriptions = desc.vertex_buffers;
    info.vertex_input_state.num_vertex_buffers = desc.num_vertex_buffers;
    info.vertex_input_state.vertex_attributes = desc.vertex_attributes;
    info.vertex_input_state.num_vertex_attributes = desc.num_vertex_attributes;
    info.primitive_type = desc.primitive;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = desc.cull;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.rasterizer_state.enable_depth_bias = desc.depth_bias;
    info.rasterizer_state.depth_bias_constant_factor = desc.depth_bias_constant;
    info.rasterizer_state.depth_bias_slope_factor = desc.depth_bias_slope;
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    const bool has_depth = desc.depth_format != SDL_GPU_TEXTUREFORMAT_INVALID;
    info.depth_stencil_state.enable_depth_test = has_depth && desc.depth_test;
    info.depth_stencil_state.enable_depth_write = has_depth && desc.depth_write;
    info.depth_stencil_state.compare_op = desc.depth_compare;
    const bool has_color = desc.color_format != SDL_GPU_TEXTUREFORMAT_INVALID;
    info.target_info.color_target_descriptions = has_color ? &color_desc : nullptr;
    info.target_info.num_color_targets = has_color ? 1u : 0u;
    info.target_info.has_depth_stencil_target = has_depth;
    info.target_info.depth_stencil_format = has_depth ? desc.depth_format : SDL_GPU_TEXTUREFORMAT_INVALID;

    SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(device_, &info);
    SDL_ReleaseGPUShader(device_, vs);
    SDL_ReleaseGPUShader(device_, ps);
    if (p == nullptr) {
        last_error_ = std::string("SDL_CreateGPUGraphicsPipeline(") + (desc.name != nullptr ? desc.name : "?") +
                      ") failed: " + SDL_GetError();
        return GpuPipeline{};
    }
    return GpuPipeline{device_, p};
}

bool Gpu3DDevice::upload_buffer(const GpuBuffer& dst, const void* data, uint32_t size, uint32_t offset) {
    if (device_ == nullptr || !dst || data == nullptr || size == 0u || offset > dst.size() ||
        size > dst.size() - offset) {
        last_error_ = "Gpu3DDevice::upload_buffer: invalid arguments";
        return false;
    }
    Gpu3DContext ctx(*this);
    if (!ctx.begin()) return false;
    if (!ctx.upload(dst, data, size, offset)) {
        ctx.cancel();
        return false;
    }
    return ctx.submit(false);
}

bool Gpu3DDevice::generate_mips(const GpuTexture& texture) {
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (!cmd) return false;
    SDL_GenerateMipmapsForGPUTexture(cmd, texture.get());
    return SDL_SubmitGPUCommandBuffer(cmd);
}

bool Gpu3DDevice::upload_texture(const GpuTexture& dst, uint32_t layer, const void* pixels, size_t byte_size) {
    const uint32_t bpt = texel_bytes(dst.format());
    if (device_ == nullptr || !dst || pixels == nullptr || bpt == 0u || layer >= dst.layers()) {
        last_error_ = "Gpu3DDevice::upload_texture: invalid arguments";
        return false;
    }
    const size_t need = static_cast<size_t>(dst.width()) * static_cast<size_t>(dst.height()) * bpt;
    if (byte_size < need || need > 0xFFFFFFFFu) {
        last_error_ = "Gpu3DDevice::upload_texture: pixel data too small";
        return false;
    }
    SDL_GPUTransferBufferCreateInfo tinfo{};
    tinfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tinfo.size = static_cast<uint32_t>(need);
    SDL_GPUTransferBuffer* xfer = SDL_CreateGPUTransferBuffer(device_, &tinfo);
    if (xfer == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTransferBuffer failed: ") + SDL_GetError();
        return false;
    }
    void* mapped = SDL_MapGPUTransferBuffer(device_, xfer, false);
    if (mapped == nullptr) {
        last_error_ = std::string("SDL_MapGPUTransferBuffer failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }
    std::memcpy(mapped, pixels, need);
    SDL_UnmapGPUTransferBuffer(device_, xfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        last_error_ = std::string("SDL_AcquireGPUCommandBuffer failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = xfer;
    src.offset = 0u;
    src.pixels_per_row = dst.width();
    src.rows_per_layer = dst.height();
    SDL_GPUTextureRegion region{};
    region.texture = dst.get();
    region.mip_level = 0u;
    region.layer = layer;
    region.w = dst.width();
    region.h = dst.height();
    region.d = 1u;
    SDL_UploadToGPUTexture(copy, &src, &region, false);
    SDL_EndGPUCopyPass(copy);
    const bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_, xfer);
    if (!ok) last_error_ = std::string("SDL_SubmitGPUCommandBuffer(texture upload) failed: ") + SDL_GetError();
    return ok;
}

bool Gpu3DDevice::read_texture(const GpuTexture& src, uint32_t layer, void* out_pixels, size_t byte_size) {
    if (!src || layer != 0u) {
        last_error_ = "Gpu3DDevice::read_texture: only layer 0 of a valid texture is supported";
        return false;
    }
    return read_texture_raw(src.get(), src.width(), src.height(), texel_bytes(src.format()), out_pixels, byte_size);
}

bool Gpu3DDevice::read_texture_raw(SDL_GPUTexture* src, uint32_t w, uint32_t h, uint32_t bytes_per_texel,
                                   void* out_pixels, size_t byte_size) {
    if (device_ == nullptr || src == nullptr || out_pixels == nullptr || bytes_per_texel == 0u || w == 0u || h == 0u) {
        last_error_ = "Gpu3DDevice::read_texture_raw: invalid arguments";
        return false;
    }
    const size_t need = static_cast<size_t>(w) * static_cast<size_t>(h) * bytes_per_texel;
    if (byte_size < need || need > 0xFFFFFFFFu) {
        last_error_ = "Gpu3DDevice::read_texture_raw: output buffer too small";
        return false;
    }
    SDL_GPUTransferBufferCreateInfo tinfo{};
    tinfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    tinfo.size = static_cast<uint32_t>(need);
    SDL_GPUTransferBuffer* xfer = SDL_CreateGPUTransferBuffer(device_, &tinfo);
    if (xfer == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTransferBuffer(download) failed: ") + SDL_GetError();
        return false;
    }
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        last_error_ = std::string("SDL_AcquireGPUCommandBuffer failed: ") + SDL_GetError();
        return false;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region{};
    region.texture = src;
    region.w = w;
    region.h = h;
    region.d = 1u;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = xfer;
    dst.offset = 0u;
    dst.pixels_per_row = w;
    dst.rows_per_layer = h;
    SDL_DownloadFromGPUTexture(copy, &region, &dst);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        last_error_ = std::string("SDL_SubmitGPUCommandBufferAndAcquireFence failed: ") + SDL_GetError();
        return false;
    }
    SDL_WaitForGPUFences(device_, true, &fence, 1u);
    SDL_ReleaseGPUFence(device_, fence);
    void* mapped = SDL_MapGPUTransferBuffer(device_, xfer, false);
    const bool ok = mapped != nullptr;
    if (ok) {
        std::memcpy(out_pixels, mapped, need);
        SDL_UnmapGPUTransferBuffer(device_, xfer);
    } else {
        last_error_ = std::string("SDL_MapGPUTransferBuffer(download) failed: ") + SDL_GetError();
    }
    SDL_ReleaseGPUTransferBuffer(device_, xfer);
    return ok;
}

// ------------------------------------------------------------------------------------------------
// Context
// ------------------------------------------------------------------------------------------------
Gpu3DContext::~Gpu3DContext() {
    if (cmd_ != nullptr) {
        if (pass_ != nullptr || stats_.passes > 0u || !pending_.empty()) {
            submit(false);
        } else {
            cancel();
        }
    }
    if (transfer_ != nullptr && device_.raw() != nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_.raw(), transfer_);
    }
    transfer_ = nullptr;
}

bool Gpu3DContext::begin(SDL_GPUCommandBuffer* external) {
    if (!device_.valid() || cmd_ != nullptr) return false;
    stats_ = Gpu3DFrameStats{};
    staging_.clear();
    pending_.clear();
    external_ = external != nullptr;
    cmd_ = external_ ? external : SDL_AcquireGPUCommandBuffer(device_.raw());
    return cmd_ != nullptr;
}

bool Gpu3DContext::upload(const GpuBuffer& dst, const void* data, uint32_t size, uint32_t offset) {
    if (cmd_ == nullptr || !dst || data == nullptr || size == 0u || offset > dst.size() || size > dst.size() - offset) {
        return false;
    }
    const size_t src_offset = staging_.size();
    if (src_offset + size > 0xFFFFFFFFu) return false;
    staging_.resize(src_offset + size);
    std::memcpy(staging_.data() + src_offset, data, size);
    pending_.push_back(PendingUpload{dst.get(), offset, static_cast<uint32_t>(src_offset), size,
                                     offset == 0u && size == dst.size()});
    ++stats_.uploads;
    stats_.upload_bytes += size;
    return true;
}

bool Gpu3DContext::flush_uploads() {
    if (pending_.empty()) return true;
    if (cmd_ == nullptr || pass_ != nullptr) return false;
    SDL_GPUDevice* dev = device_.raw();
    const uint32_t need = static_cast<uint32_t>(staging_.size());
    if (transfer_ == nullptr || transfer_cap_ < need) {
        if (transfer_ != nullptr) SDL_ReleaseGPUTransferBuffer(dev, transfer_);
        SDL_GPUTransferBufferCreateInfo info{};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = std::max<uint32_t>(need, 64u * 1024u);
        transfer_ = SDL_CreateGPUTransferBuffer(dev, &info);
        transfer_cap_ = transfer_ != nullptr ? info.size : 0u;
        if (transfer_ == nullptr) return false;
    }
    // cycle = true: earlier frames may still be reading the previous contents of this transfer buffer.
    void* mapped = SDL_MapGPUTransferBuffer(dev, transfer_, true);
    if (mapped == nullptr) return false;
    std::memcpy(mapped, staging_.data(), staging_.size());
    SDL_UnmapGPUTransferBuffer(dev, transfer_);

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd_);
    for (const PendingUpload& up : pending_) {
        SDL_GPUTransferBufferLocation src{};
        src.transfer_buffer = transfer_;
        src.offset = up.src_offset;
        SDL_GPUBufferRegion dst{};
        dst.buffer = up.dst;
        dst.offset = up.dst_offset;
        dst.size = up.size;
        // Whole-buffer writes may cycle (no stall on in-flight frames); partial writes must preserve contents.
        SDL_UploadToGPUBuffer(copy, &src, &dst, up.whole_buffer);
    }
    SDL_EndGPUCopyPass(copy);
    pending_.clear();
    staging_.clear();
    return true;
}

bool Gpu3DContext::begin_pass(const Gpu3DPassDesc& desc) {
    if (cmd_ == nullptr) return false;
    if (pass_ != nullptr) end_pass();
    if (!flush_uploads()) return false;
    if (desc.color == nullptr && desc.depth == nullptr) return false;

    SDL_GPUColorTargetInfo color{};
    if (desc.color != nullptr) {
        color.texture = desc.color;
        color.clear_color = desc.clear_rgba;
        color.load_op = desc.clear_color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        color.store_op = SDL_GPU_STOREOP_STORE;
        color.cycle = false;
    }
    SDL_GPUDepthStencilTargetInfo depth{};
    if (desc.depth != nullptr) {
        depth.texture = desc.depth;
        depth.clear_depth = desc.clear_depth_value;
        depth.load_op = desc.clear_depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        depth.store_op = desc.store_depth ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE;
        depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        depth.cycle = desc.clear_depth;
    }
    pass_ = SDL_BeginGPURenderPass(cmd_, desc.color != nullptr ? &color : nullptr, desc.color != nullptr ? 1u : 0u,
                                   desc.depth != nullptr ? &depth : nullptr);
    if (pass_ != nullptr) ++stats_.passes;
    return pass_ != nullptr;
}

void Gpu3DContext::end_pass() {
    if (pass_ != nullptr) {
        SDL_EndGPURenderPass(pass_);
        pass_ = nullptr;
    }
}

void Gpu3DContext::bind_pipeline(const GpuPipeline& pipeline) {
    if (pass_ != nullptr && pipeline) SDL_BindGPUGraphicsPipeline(pass_, pipeline.get());
}

void Gpu3DContext::set_viewport(float x, float y, float w, float h) {
    if (pass_ == nullptr) return;
    SDL_GPUViewport vp{};
    vp.x = x;
    vp.y = y;
    vp.w = w;
    vp.h = h;
    vp.min_depth = 0.0f;
    vp.max_depth = 1.0f;
    SDL_SetGPUViewport(pass_, &vp);
}

void Gpu3DContext::set_scissor(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (pass_ == nullptr) return;
    const SDL_Rect r{x, y, w, h};
    SDL_SetGPUScissor(pass_, &r);
}

void Gpu3DContext::push_vertex_uniforms(uint32_t slot, const void* data, uint32_t size) {
    if (cmd_ != nullptr && data != nullptr && size > 0u) SDL_PushGPUVertexUniformData(cmd_, slot, data, size);
}

void Gpu3DContext::push_fragment_uniforms(uint32_t slot, const void* data, uint32_t size) {
    if (cmd_ != nullptr && data != nullptr && size > 0u) SDL_PushGPUFragmentUniformData(cmd_, slot, data, size);
}

void Gpu3DContext::bind_vertex_buffer(uint32_t slot, const GpuBuffer& buffer, uint32_t offset) {
    if (pass_ == nullptr || !buffer) return;
    SDL_GPUBufferBinding b{};
    b.buffer = buffer.get();
    b.offset = offset;
    SDL_BindGPUVertexBuffers(pass_, slot, &b, 1u);
}

void Gpu3DContext::bind_index_buffer(const GpuBuffer& buffer, bool index32) {
    if (pass_ == nullptr || !buffer) return;
    SDL_GPUBufferBinding b{};
    b.buffer = buffer.get();
    b.offset = 0u;
    SDL_BindGPUIndexBuffer(pass_, &b, index32 ? SDL_GPU_INDEXELEMENTSIZE_32BIT : SDL_GPU_INDEXELEMENTSIZE_16BIT);
}

void Gpu3DContext::bind_vertex_texture(uint32_t slot, SDL_GPUTexture* texture, const GpuSampler& sampler) {
    if (pass_ == nullptr || texture == nullptr || !sampler) return;
    SDL_GPUTextureSamplerBinding b{};
    b.texture = texture;
    b.sampler = sampler.get();
    SDL_BindGPUVertexSamplers(pass_, slot, &b, 1u);
}

void Gpu3DContext::bind_fragment_texture(uint32_t slot, SDL_GPUTexture* texture, const GpuSampler& sampler) {
    if (pass_ == nullptr || texture == nullptr || !sampler) return;
    SDL_GPUTextureSamplerBinding b{};
    b.texture = texture;
    b.sampler = sampler.get();
    SDL_BindGPUFragmentSamplers(pass_, slot, &b, 1u);
}

void Gpu3DContext::draw(uint32_t vertices, uint32_t instances, uint32_t first_vertex, uint32_t first_instance) {
    if (pass_ == nullptr || vertices == 0u || instances == 0u) return;
    SDL_DrawGPUPrimitives(pass_, vertices, instances, first_vertex, first_instance);
    ++stats_.draws;
    stats_.instances += instances;
}

void Gpu3DContext::draw_indexed(uint32_t indices, uint32_t instances, uint32_t first_index, int32_t vertex_offset,
                                uint32_t first_instance) {
    if (pass_ == nullptr || indices == 0u || instances == 0u) return;
    SDL_DrawGPUIndexedPrimitives(pass_, indices, instances, first_index, vertex_offset, first_instance);
    ++stats_.draws;
    stats_.instances += instances;
}

bool Gpu3DContext::submit(bool wait) {
    if (cmd_ == nullptr) return false;
    end_pass();
    const bool flushed = flush_uploads();
    SDL_GPUCommandBuffer* cmd = cmd_;
    cmd_ = nullptr;
    if (external_) {
        external_ = false;
        return flushed;
    }
    if (!wait) return SDL_SubmitGPUCommandBuffer(cmd) && flushed;
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == nullptr) return false;
    SDL_WaitForGPUFences(device_.raw(), true, &fence, 1u);
    SDL_ReleaseGPUFence(device_.raw(), fence);
    return flushed;
}

void Gpu3DContext::cancel() {
    if (cmd_ == nullptr) return;
    end_pass();
    pending_.clear();
    staging_.clear();
    if (!external_) {
        if (stats_.passes == 0u) {
            SDL_CancelGPUCommandBuffer(cmd_);
        } else {
            SDL_SubmitGPUCommandBuffer(cmd_);
        }
    }
    cmd_ = nullptr;
    external_ = false;
}

}  // namespace ants::app::render3d::gpu
