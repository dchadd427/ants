// SdlGpu2dBackend (Epic #339 Stage 2): SDL3 SDL_GPU 2D rendering backend targeting
// Direct3D 12 (DXIL), Metal (MSL), and Vulkan (SPIR-V) behind IRenderBackend2D.

#include "ants_app/render_backend_gpu.hpp"
#include "ants_app/canvas_layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace ants::app {

namespace {

#include "gpu2d_shaders.inc"

constexpr size_t kMaxGpuBatchQuads = 4096u;
constexpr size_t kMaxGpuBatchVerts = kMaxGpuBatchQuads * 6u;
constexpr SDL_GPUTextureFormat kCanvasFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

SDL_GPUColorTargetBlendState make_blend_state(BlendMode mode) noexcept {
    SDL_GPUColorTargetBlendState st{};
    st.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G |
                          SDL_GPU_COLORCOMPONENT_B | SDL_GPU_COLORCOMPONENT_A;
    st.enable_color_write_mask = true;
    if (mode == BlendMode::None) {
        st.enable_blend = false;
    } else if (mode == BlendMode::Blend) {
        st.enable_blend = true;
        st.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        st.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        st.color_blend_op = SDL_GPU_BLENDOP_ADD;
        st.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        st.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        st.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    } else {
        st.enable_blend = true;
        st.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        st.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        st.color_blend_op = SDL_GPU_BLENDOP_ADD;
        st.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        st.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        st.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    }
    return st;
}

std::vector<uint8_t> pack_tight_rgba_gpu(const uint8_t* src, int32_t w, int32_t h, int32_t pitch) {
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

GpuShaderSelection SdlGpu2dBackend::select_shader_format(SDL_GPUShaderFormat supported_formats) noexcept {
    GpuShaderSelection sel{};
    if ((supported_formats & SDL_GPU_SHADERFORMAT_DXIL) != 0u) {
        sel.format = SDL_GPU_SHADERFORMAT_DXIL;
        sel.vs_code = kGpu2dVsDxil;
        sel.vs_size = sizeof(kGpu2dVsDxil);
        sel.ps_code = kGpu2dPsDxil;
        sel.ps_size = sizeof(kGpu2dPsDxil);
        return sel;
    }
    if ((supported_formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0u) {
        sel.format = SDL_GPU_SHADERFORMAT_SPIRV;
        sel.vs_code = kGpu2dVsSpirv;
        sel.vs_size = sizeof(kGpu2dVsSpirv);
        sel.ps_code = kGpu2dPsSpirv;
        sel.ps_size = sizeof(kGpu2dPsSpirv);
        return sel;
    }
    if ((supported_formats & SDL_GPU_SHADERFORMAT_MSL) != 0u) {
        sel.format = SDL_GPU_SHADERFORMAT_MSL;
        sel.vs_code = kGpu2dMslSource;
        sel.vs_size = sizeof(kGpu2dMslSource) - 1u;  // strip trailing NUL byte for MSL source length
        sel.ps_code = kGpu2dMslSource;
        sel.ps_size = sizeof(kGpu2dMslSource) - 1u;
        return sel;
    }
    return sel;
}

SdlGpu2dBackend::~SdlGpu2dBackend() {
    shutdown();
}

bool SdlGpu2dBackend::init(SDL_Window* window, const char* preferred_driver, bool debug_mode) {
    shutdown();
    if (window == nullptr) {
        last_error_ = "SdlGpu2dBackend::init called with null window";
        return false;
    }

    const char* vid = SDL_GetCurrentVideoDriver();
    if (vid != nullptr && std::strcmp(vid, "dummy") == 0) {
        last_error_ = "SDL_GPU is unavailable under dummy video driver";
        return false;
    }

    device_ = SDL_CreateGPUDevice(supported_shader_formats(), debug_mode, preferred_driver);
    if (device_ == nullptr) {
        last_error_ = std::string("SDL_CreateGPUDevice failed: ") + SDL_GetError();
        return false;
    }

    window_ = window;
    if (!SDL_ClaimWindowForGPUDevice(device_, window_)) {
        last_error_ = std::string("SDL_ClaimWindowForGPUDevice failed: ") + SDL_GetError();
        shutdown();
        return false;
    }
    window_claimed_ = true;

    const char* drv = SDL_GetGPUDeviceDriver(device_);
    driver_name_ = drv != nullptr ? std::string(drv) : std::string("unknown");

    SDL_GPUSamplerCreateInfo near_info{};
    near_info.min_filter = SDL_GPU_FILTER_NEAREST;
    near_info.mag_filter = SDL_GPU_FILTER_NEAREST;
    near_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    near_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    near_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    near_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_nearest_ = SDL_CreateGPUSampler(device_, &near_info);

    SDL_GPUSamplerCreateInfo lin_info{};
    lin_info.min_filter = SDL_GPU_FILTER_LINEAR;
    lin_info.mag_filter = SDL_GPU_FILTER_LINEAR;
    lin_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    lin_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    lin_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    lin_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_linear_ = SDL_CreateGPUSampler(device_, &lin_info);
    if (sampler_nearest_ == nullptr || sampler_linear_ == nullptr) {
        last_error_ = std::string("SDL_CreateGPUSampler failed: ") + SDL_GetError();
        shutdown();
        return false;
    }

    if (!create_pipelines()) {
        shutdown();
        return false;
    }

    SDL_GPUTextureCreateInfo winfo{};
    winfo.type = SDL_GPU_TEXTURETYPE_2D;
    winfo.format = kCanvasFormat;
    winfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    winfo.width = 1u;
    winfo.height = 1u;
    winfo.layer_count_or_depth = 1u;
    winfo.num_levels = 1u;
    winfo.sample_count = SDL_GPU_SAMPLECOUNT_1;
    white_tex_ = SDL_CreateGPUTexture(device_, &winfo);
    if (white_tex_ == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTexture(white) failed: ") + SDL_GetError();
        shutdown();
        return false;
    }
    const uint8_t white_px[4] = {255u, 255u, 255u, 255u};
    if (!upload_texture_data(white_tex_, 1, 1, white_px, 4)) {
        shutdown();
        return false;
    }

    if (!ensure_canvas_texture()) {
        shutdown();
        return false;
    }

    set_swap_interval(1);
    batch_.reserve(1024u);
    last_error_.clear();
    return true;
}

void SdlGpu2dBackend::shutdown() {
    batch_.clear();
    if (device_ != nullptr) {
        SDL_WaitForGPUIdle(device_);
        for (auto& kv : textures_) {
            if (kv.second.gpu_tex != nullptr) {
                SDL_ReleaseGPUTexture(device_, kv.second.gpu_tex);
            }
        }
        textures_.clear();
        if (canvas_tex_ != nullptr) {
            SDL_ReleaseGPUTexture(device_, canvas_tex_);
            canvas_tex_ = nullptr;
        }
        if (white_tex_ != nullptr) {
            SDL_ReleaseGPUTexture(device_, white_tex_);
            white_tex_ = nullptr;
        }
        if (vertex_xfer_ != nullptr) {
            SDL_ReleaseGPUTransferBuffer(device_, vertex_xfer_);
            vertex_xfer_ = nullptr;
        }
        if (vertex_buf_ != nullptr) {
            SDL_ReleaseGPUBuffer(device_, vertex_buf_);
            vertex_buf_ = nullptr;
        }
        if (pipeline_none_ != nullptr) {
            SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_none_);
            pipeline_none_ = nullptr;
        }
        if (pipeline_blend_ != nullptr) {
            SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_blend_);
            pipeline_blend_ = nullptr;
        }
        if (pipeline_add_ != nullptr) {
            SDL_ReleaseGPUGraphicsPipeline(device_, pipeline_add_);
            pipeline_add_ = nullptr;
        }
        if (sampler_nearest_ != nullptr) {
            SDL_ReleaseGPUSampler(device_, sampler_nearest_);
            sampler_nearest_ = nullptr;
        }
        if (sampler_linear_ != nullptr) {
            SDL_ReleaseGPUSampler(device_, sampler_linear_);
            sampler_linear_ = nullptr;
        }
        if (window_claimed_ && window_ != nullptr) {
            SDL_ReleaseWindowFromGPUDevice(device_, window_);
        }
        SDL_DestroyGPUDevice(device_);
        device_ = nullptr;
    }
    window_claimed_ = false;
    window_ = nullptr;
    driver_name_.clear();
    active_shader_format_ = 0;
    canvas_w_ = 0;
    canvas_h_ = 0;
    vertex_cap_bytes_ = 0u;
    current_target_ = TextureHandle{0};
    default_clip_enabled_ = false;
    default_clip_rect_ = SDL_Rect{0, 0, 0, 0};
    batch_tex_ = nullptr;
}

bool SdlGpu2dBackend::create_pipelines() {
    const SDL_GPUShaderFormat supported = SDL_GetGPUShaderFormats(device_);
    const GpuShaderSelection sel = select_shader_format(supported);
    if (!sel.valid()) {
        last_error_ = "SDL_GPU device supports none of DXIL, SPIR-V, or MSL";
        return false;
    }
    active_shader_format_ = sel.format;

    SDL_GPUShaderCreateInfo vs_info{};
    vs_info.code = sel.vs_code;
    vs_info.code_size = sel.vs_size;
    vs_info.entrypoint = sel.vs_entry;
    vs_info.format = sel.format;
    vs_info.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    vs_info.num_uniform_buffers = 1u;
    SDL_GPUShader* vs = SDL_CreateGPUShader(device_, &vs_info);
    if (vs == nullptr) {
        last_error_ = std::string("SDL_CreateGPUShader(vertex) failed: ") + SDL_GetError();
        return false;
    }

    SDL_GPUShaderCreateInfo ps_info{};
    ps_info.code = sel.ps_code;
    ps_info.code_size = sel.ps_size;
    ps_info.entrypoint = sel.ps_entry;
    ps_info.format = sel.format;
    ps_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    ps_info.num_samplers = 1u;
    SDL_GPUShader* ps = SDL_CreateGPUShader(device_, &ps_info);
    if (ps == nullptr) {
        last_error_ = std::string("SDL_CreateGPUShader(fragment) failed: ") + SDL_GetError();
        SDL_ReleaseGPUShader(device_, vs);
        return false;
    }

    SDL_GPUVertexBufferDescription vb_desc{};
    vb_desc.slot = 0u;
    vb_desc.pitch = static_cast<Uint32>(sizeof(Vertex));
    vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
    vb_desc.instance_step_rate = 0u;

    SDL_GPUVertexAttribute attrs[3]{};
    attrs[0].location = 0u;
    attrs[0].buffer_slot = 0u;
    attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attrs[0].offset = static_cast<Uint32>(offsetof(Vertex, x));

    attrs[1].location = 1u;
    attrs[1].buffer_slot = 0u;
    attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attrs[1].offset = static_cast<Uint32>(offsetof(Vertex, u));

    attrs[2].location = 2u;
    attrs[2].buffer_slot = 0u;
    attrs[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    attrs[2].offset = static_cast<Uint32>(offsetof(Vertex, r));

    auto make_pipe = [&](BlendMode mode) -> SDL_GPUGraphicsPipeline* {
        SDL_GPUColorTargetDescription color_desc{};
        color_desc.format = kCanvasFormat;
        color_desc.blend_state = make_blend_state(mode);

        SDL_GPUGraphicsPipelineCreateInfo info{};
        info.vertex_shader = vs;
        info.fragment_shader = ps;
        info.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
        info.vertex_input_state.num_vertex_buffers = 1u;
        info.vertex_input_state.vertex_attributes = attrs;
        info.vertex_input_state.num_vertex_attributes = 3u;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        info.target_info.color_target_descriptions = &color_desc;
        info.target_info.num_color_targets = 1u;
        info.target_info.has_depth_stencil_target = false;
        return SDL_CreateGPUGraphicsPipeline(device_, &info);
    };

    pipeline_none_ = make_pipe(BlendMode::None);
    pipeline_blend_ = make_pipe(BlendMode::Blend);
    pipeline_add_ = make_pipe(BlendMode::Add);

    SDL_ReleaseGPUShader(device_, vs);
    SDL_ReleaseGPUShader(device_, ps);

    if (pipeline_none_ == nullptr || pipeline_blend_ == nullptr || pipeline_add_ == nullptr) {
        last_error_ = std::string("SDL_CreateGPUGraphicsPipeline failed: ") + SDL_GetError();
        return false;
    }
    return true;
}

bool SdlGpu2dBackend::ensure_canvas_texture() {
    if (device_ == nullptr || window_ == nullptr) return false;
    int32_t out_w = 0;
    int32_t out_h = 0;
    get_output_size(out_w, out_h);
    if (out_w <= 0) out_w = 1;
    if (out_h <= 0) out_h = 1;
    if (canvas_tex_ != nullptr && canvas_w_ == out_w && canvas_h_ == out_h) {
        return true;
    }
    if (canvas_tex_ != nullptr) {
        SDL_WaitForGPUIdle(device_);
        SDL_ReleaseGPUTexture(device_, canvas_tex_);
        canvas_tex_ = nullptr;
    }
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = kCanvasFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = static_cast<Uint32>(out_w);
    info.height = static_cast<Uint32>(out_h);
    info.layer_count_or_depth = 1u;
    info.num_levels = 1u;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    canvas_tex_ = SDL_CreateGPUTexture(device_, &info);
    if (canvas_tex_ == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTexture(canvas) failed: ") + SDL_GetError();
        canvas_w_ = 0;
        canvas_h_ = 0;
        return false;
    }
    canvas_w_ = out_w;
    canvas_h_ = out_h;
    return true;
}

bool SdlGpu2dBackend::ensure_vertex_capacity(size_t byte_size) {
    if (device_ == nullptr || byte_size == 0u) return false;
    if (vertex_buf_ != nullptr && vertex_xfer_ != nullptr && vertex_cap_bytes_ >= byte_size) {
        return true;
    }
    if (vertex_xfer_ != nullptr) {
        SDL_ReleaseGPUTransferBuffer(device_, vertex_xfer_);
        vertex_xfer_ = nullptr;
    }
    if (vertex_buf_ != nullptr) {
        SDL_ReleaseGPUBuffer(device_, vertex_buf_);
        vertex_buf_ = nullptr;
    }
    const size_t cap = std::max<size_t>(byte_size, 65536u);
    SDL_GPUBufferCreateInfo binfo{};
    binfo.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    binfo.size = static_cast<Uint32>(cap);
    vertex_buf_ = SDL_CreateGPUBuffer(device_, &binfo);

    SDL_GPUTransferBufferCreateInfo xinfo{};
    xinfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    xinfo.size = static_cast<Uint32>(cap);
    vertex_xfer_ = SDL_CreateGPUTransferBuffer(device_, &xinfo);

    if (vertex_buf_ == nullptr || vertex_xfer_ == nullptr) {
        last_error_ = std::string("Failed to allocate SDL_GPU vertex buffers: ") + SDL_GetError();
        vertex_cap_bytes_ = 0u;
        return false;
    }
    vertex_cap_bytes_ = cap;
    return true;
}

bool SdlGpu2dBackend::upload_texture_data(SDL_GPUTexture* dst_tex, int32_t w, int32_t h,
                                          const uint8_t* rgba_pixels, int32_t pitch) {
    if (device_ == nullptr || dst_tex == nullptr || rgba_pixels == nullptr || w <= 0 || h <= 0) {
        return false;
    }
    const size_t row_bytes = static_cast<size_t>(w) * 4u;
    const int32_t src_pitch = pitch > 0 ? pitch : static_cast<int32_t>(row_bytes);
    const size_t total_bytes = row_bytes * static_cast<size_t>(h);

    SDL_GPUTransferBufferCreateInfo xinfo{};
    xinfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    xinfo.size = static_cast<Uint32>(total_bytes);
    SDL_GPUTransferBuffer* xfer = SDL_CreateGPUTransferBuffer(device_, &xinfo);
    if (xfer == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTransferBuffer(upload) failed: ") + SDL_GetError();
        return false;
    }
    void* mapped = SDL_MapGPUTransferBuffer(device_, xfer, false);
    if (mapped == nullptr) {
        last_error_ = std::string("SDL_MapGPUTransferBuffer(upload) failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }
    if (static_cast<size_t>(src_pitch) == row_bytes) {
        std::memcpy(mapped, rgba_pixels, total_bytes);
    } else {
        const std::vector<uint8_t> tight = pack_tight_rgba_gpu(rgba_pixels, w, h, src_pitch);
        std::memcpy(mapped, tight.data(), total_bytes);
    }
    SDL_UnmapGPUTransferBuffer(device_, xfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        last_error_ = std::string("SDL_AcquireGPUCommandBuffer(upload) failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = xfer;
    src.offset = 0u;
    src.pixels_per_row = static_cast<Uint32>(w);
    src.rows_per_layer = static_cast<Uint32>(h);

    SDL_GPUTextureRegion dst{};
    dst.texture = dst_tex;
    dst.w = static_cast<Uint32>(w);
    dst.h = static_cast<Uint32>(h);
    dst.d = 1u;

    SDL_UploadToGPUTexture(copy, &src, &dst, false);
    SDL_EndGPUCopyPass(copy);
    const bool ok = SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_, xfer);
    if (!ok) {
        last_error_ = std::string("SDL_SubmitGPUCommandBuffer(upload) failed: ") + SDL_GetError();
    }
    return ok;
}

void SdlGpu2dBackend::set_logical_size(int32_t w, int32_t h) {
    flush();
    logical_w_ = (w > 0 && h > 0) ? w : 0;
    logical_h_ = (w > 0 && h > 0) ? h : 0;
}

void SdlGpu2dBackend::get_logical_size(int32_t& w, int32_t& h) const noexcept {
    w = logical_w_;
    h = logical_h_;
}

void SdlGpu2dBackend::get_output_size(int32_t& out_w, int32_t& out_h) const noexcept {
    out_w = 0;
    out_h = 0;
    if (window_ == nullptr) return;
    int w = 0;
    int h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    out_w = static_cast<int32_t>(w);
    out_h = static_cast<int32_t>(h);
}

void SdlGpu2dBackend::get_window_size(int32_t& win_w, int32_t& win_h) const noexcept {
    win_w = 0;
    win_h = 0;
    if (window_ == nullptr) return;
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(window_, &w, &h);
    win_w = static_cast<int32_t>(w);
    win_h = static_cast<int32_t>(h);
}

void SdlGpu2dBackend::window_to_logical(float win_x, float win_y, float& log_x, float& log_y) const noexcept {
    int32_t ww = 0, wh = 0, ow = 0, oh = 0;
    get_window_size(ww, wh);
    get_output_size(ow, oh);
    Gl2dBackend::map_window_to_logical(win_x, win_y, ww, wh, ow, oh, logical_w_, logical_h_, log_x, log_y);
}

void SdlGpu2dBackend::logical_to_window(float log_x, float log_y, int32_t& win_x, int32_t& win_y) const noexcept {
    int32_t ww = 0, wh = 0, ow = 0, oh = 0;
    get_window_size(ww, wh);
    get_output_size(ow, oh);
    Gl2dBackend::map_logical_to_window(log_x, log_y, ww, wh, ow, oh, logical_w_, logical_h_, win_x, win_y);
}

TextureHandle SdlGpu2dBackend::create_texture_rgba(int32_t w, int32_t h, TextureAccess access,
                                                   const uint8_t* rgba_pixels, int32_t pitch) {
    if (device_ == nullptr || w <= 0 || h <= 0) return TextureHandle{0};
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = kCanvasFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    if (access == TextureAccess::Target) {
        info.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    }
    info.width = static_cast<Uint32>(w);
    info.height = static_cast<Uint32>(h);
    info.layer_count_or_depth = 1u;
    info.num_levels = 1u;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;

    SDL_GPUTexture* gpu_tex = SDL_CreateGPUTexture(device_, &info);
    if (gpu_tex == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTexture failed: ") + SDL_GetError();
        return TextureHandle{0};
    }

    if (rgba_pixels != nullptr) {
        if (!upload_texture_data(gpu_tex, w, h, rgba_pixels, pitch)) {
            SDL_ReleaseGPUTexture(device_, gpu_tex);
            return TextureHandle{0};
        }
    }

    GpuTexture entry{};
    entry.gpu_tex = gpu_tex;
    entry.w = w;
    entry.h = h;
    entry.access = access;
    const uint64_t id = next_id_++;
    textures_.emplace(id, entry);
    return TextureHandle{id};
}

TextureHandle SdlGpu2dBackend::create_texture_from_surface(SDL_Surface* surface) {
    if (device_ == nullptr || surface == nullptr || surface->w <= 0 || surface->h <= 0) {
        return TextureHandle{0};
    }
    SDL_Surface* conv = nullptr;
    SDL_Surface* src = surface;
    if (surface->format != SDL_PIXELFORMAT_RGBA32) {
        conv = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
        if (conv == nullptr) {
            last_error_ = std::string("SDL_ConvertSurface(RGBA32) failed: ") + SDL_GetError();
            return TextureHandle{0};
        }
        src = conv;
    }
    const TextureHandle h = create_texture_rgba(src->w, src->h, TextureAccess::Static,
                                                static_cast<const uint8_t*>(src->pixels), src->pitch);
    if (conv != nullptr) SDL_DestroySurface(conv);
    return h;
}

void SdlGpu2dBackend::destroy_texture(TextureHandle tex) {
    if (!tex || device_ == nullptr) return;
    flush();
    auto it = textures_.find(tex.id);
    if (it == textures_.end()) return;
    if (current_target_ == tex) current_target_ = TextureHandle{0};
    if (it->second.gpu_tex != nullptr) {
        SDL_ReleaseGPUTexture(device_, it->second.gpu_tex);
    }
    textures_.erase(it);
}

bool SdlGpu2dBackend::update_texture_rgba(TextureHandle tex, const uint8_t* rgba_pixels, int32_t pitch) {
    if (device_ == nullptr || rgba_pixels == nullptr) return false;
    flush();
    GpuTexture* t = find_texture(tex);
    if (t == nullptr || t->gpu_tex == nullptr) return false;
    return upload_texture_data(t->gpu_tex, t->w, t->h, rgba_pixels, pitch);
}

void SdlGpu2dBackend::set_texture_blend_mode(TextureHandle tex, BlendMode mode) {
    if (GpuTexture* t = find_texture(tex)) t->blend = mode;
}

void SdlGpu2dBackend::set_texture_scale_mode(TextureHandle tex, ScaleMode mode) {
    if (GpuTexture* t = find_texture(tex)) t->scale = mode;
}

void SdlGpu2dBackend::set_texture_color_mod(TextureHandle tex, uint8_t r, uint8_t g, uint8_t b) {
    if (GpuTexture* t = find_texture(tex)) {
        t->r = r;
        t->g = g;
        t->b = b;
    }
}

void SdlGpu2dBackend::set_texture_alpha_mod(TextureHandle tex, uint8_t a) {
    if (GpuTexture* t = find_texture(tex)) t->a = a;
}

bool SdlGpu2dBackend::set_render_target(TextureHandle target) {
    if (device_ == nullptr) return false;
    flush();
    if (!target) {
        current_target_ = TextureHandle{0};
        return true;
    }
    GpuTexture* t = find_texture(target);
    if (t == nullptr || t->access != TextureAccess::Target || t->gpu_tex == nullptr) {
        last_error_ = "set_render_target called with non-target texture";
        return false;
    }
    current_target_ = target;
    return true;
}

void SdlGpu2dBackend::set_clip_rect(const SDL_Rect* rect) {
    flush();
    if (GpuTexture* t = find_texture(current_target_)) {
        if (rect != nullptr) {
            t->clip_enabled = true;
            t->clip_rect = *rect;
        } else {
            t->clip_enabled = false;
            t->clip_rect = SDL_Rect{0, 0, 0, 0};
        }
    } else {
        if (rect != nullptr) {
            default_clip_enabled_ = true;
            default_clip_rect_ = *rect;
        } else {
            default_clip_enabled_ = false;
            default_clip_rect_ = SDL_Rect{0, 0, 0, 0};
        }
    }
}

bool SdlGpu2dBackend::is_clip_enabled() const noexcept {
    if (const GpuTexture* t = find_texture(current_target_)) return t->clip_enabled;
    return default_clip_enabled_;
}

SDL_Rect SdlGpu2dBackend::get_clip_rect() const noexcept {
    if (const GpuTexture* t = find_texture(current_target_)) {
        return t->clip_enabled ? t->clip_rect : SDL_Rect{0, 0, 0, 0};
    }
    return default_clip_enabled_ ? default_clip_rect_ : SDL_Rect{0, 0, 0, 0};
}

SdlGpu2dBackend::GpuTexture* SdlGpu2dBackend::find_texture(TextureHandle h) noexcept {
    if (!h) return nullptr;
    auto it = textures_.find(h.id);
    return it != textures_.end() ? &it->second : nullptr;
}

const SdlGpu2dBackend::GpuTexture* SdlGpu2dBackend::find_texture(TextureHandle h) const noexcept {
    if (!h) return nullptr;
    auto it = textures_.find(h.id);
    return it != textures_.end() ? &it->second : nullptr;
}

SDL_GPUTexture* SdlGpu2dBackend::active_color_target(int32_t& out_w, int32_t& out_h) {
    if (GpuTexture* t = find_texture(current_target_)) {
        out_w = t->w;
        out_h = t->h;
        return t->gpu_tex;
    }
    if (!ensure_canvas_texture()) {
        out_w = 0;
        out_h = 0;
        return nullptr;
    }
    out_w = canvas_w_;
    out_h = canvas_h_;
    return canvas_tex_;
}

SDL_GPUTexture* SdlGpu2dBackend::begin_external_target(int32_t& out_w, int32_t& out_h) {
    out_w = 0;
    out_h = 0;
    if (device_ == nullptr) return nullptr;
    flush();
    return active_color_target(out_w, out_h);
}

void SdlGpu2dBackend::compute_viewport_and_scissor(int32_t target_w, int32_t target_h,
                                                   int32_t& proj_w, int32_t& proj_h,
                                                   SDL_GPUViewport& vp, SDL_Rect& scissor) const noexcept {
    vp = SDL_GPUViewport{};
    vp.min_depth = 0.0f;
    vp.max_depth = 1.0f;

    if (const GpuTexture* t = find_texture(current_target_)) {
        proj_w = t->w;
        proj_h = t->h;
        vp.x = 0.0f;
        vp.y = 0.0f;
        vp.w = static_cast<float>(t->w);
        vp.h = static_cast<float>(t->h);
        if (t->clip_enabled) {
            const int32_t x0 = std::clamp<int32_t>(t->clip_rect.x, 0, target_w);
            const int32_t y0 = std::clamp<int32_t>(t->clip_rect.y, 0, target_h);
            const int32_t x1 = std::clamp<int32_t>(t->clip_rect.x + t->clip_rect.w, x0, target_w);
            const int32_t y1 = std::clamp<int32_t>(t->clip_rect.y + t->clip_rect.h, y0, target_h);
            scissor = SDL_Rect{x0, y0, x1 - x0, y1 - y0};
        } else {
            scissor = SDL_Rect{0, 0, target_w, target_h};
        }
        return;
    }

    int32_t vp_x = 0;
    int32_t vp_y = 0;
    int32_t vp_w = target_w;
    int32_t vp_h = target_h;
    if (logical_w_ > 0 && logical_h_ > 0) {
        const LayoutRect fit = CanvasLayout{logical_w_, logical_h_}.fit(target_w, target_h).viewport;
        vp_x = fit.x;
        vp_y = fit.y;
        vp_w = fit.w;
        vp_h = fit.h;
        proj_w = logical_w_;
        proj_h = logical_h_;
    } else {
        proj_w = target_w;
        proj_h = target_h;
    }

    vp.x = static_cast<float>(vp_x);
    vp.y = static_cast<float>(vp_y);
    vp.w = static_cast<float>(vp_w);
    vp.h = static_cast<float>(vp_h);

    if (default_clip_enabled_) {
        const double sx = proj_w > 0 ? static_cast<double>(vp_w) / static_cast<double>(proj_w) : 1.0;
        const double sy = proj_h > 0 ? static_cast<double>(vp_h) / static_cast<double>(proj_h) : 1.0;
        const int32_t cx0 = vp_x + static_cast<int32_t>(std::floor(static_cast<double>(default_clip_rect_.x) * sx));
        const int32_t cy0 = vp_y + static_cast<int32_t>(std::floor(static_cast<double>(default_clip_rect_.y) * sy));
        const int32_t cx1 = vp_x + static_cast<int32_t>(std::ceil(static_cast<double>(default_clip_rect_.x + default_clip_rect_.w) * sx));
        const int32_t cy1 = vp_y + static_cast<int32_t>(std::ceil(static_cast<double>(default_clip_rect_.y + default_clip_rect_.h) * sy));
        const int32_t x0 = std::clamp<int32_t>(cx0, 0, target_w);
        const int32_t y0 = std::clamp<int32_t>(cy0, 0, target_h);
        const int32_t x1 = std::clamp<int32_t>(cx1, x0, target_w);
        const int32_t y1 = std::clamp<int32_t>(cy1, y0, target_h);
        scissor = SDL_Rect{x0, y0, x1 - x0, y1 - y0};
    } else {
        scissor = SDL_Rect{0, 0, target_w, target_h};
    }
}

void SdlGpu2dBackend::flush() {
    if (device_ == nullptr || batch_.empty()) {
        batch_.clear();
        return;
    }
    int32_t target_w = 0;
    int32_t target_h = 0;
    SDL_GPUTexture* target_tex = active_color_target(target_w, target_h);
    if (target_tex == nullptr || target_w <= 0 || target_h <= 0) {
        batch_.clear();
        return;
    }

    int32_t proj_w = target_w;
    int32_t proj_h = target_h;
    SDL_GPUViewport vp{};
    SDL_Rect scissor{0, 0, target_w, target_h};
    compute_viewport_and_scissor(target_w, target_h, proj_w, proj_h, vp, scissor);
    if (scissor.w <= 0 || scissor.h <= 0 || proj_w <= 0 || proj_h <= 0) {
        batch_.clear();
        return;
    }

    const size_t bytes = batch_.size() * sizeof(Vertex);
    if (!ensure_vertex_capacity(bytes)) {
        batch_.clear();
        return;
    }

    void* mapped = SDL_MapGPUTransferBuffer(device_, vertex_xfer_, true);
    if (mapped == nullptr) {
        batch_.clear();
        return;
    }
    std::memcpy(mapped, batch_.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, vertex_xfer_);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        batch_.clear();
        return;
    }

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation xloc{};
    xloc.transfer_buffer = vertex_xfer_;
    xloc.offset = 0u;
    SDL_GPUBufferRegion dreg{};
    dreg.buffer = vertex_buf_;
    dreg.offset = 0u;
    dreg.size = static_cast<Uint32>(bytes);
    SDL_UploadToGPUBuffer(copy, &xloc, &dreg, true);
    SDL_EndGPUCopyPass(copy);

    SDL_GPUColorTargetInfo color_target{};
    color_target.texture = target_tex;
    color_target.load_op = SDL_GPU_LOADOP_LOAD;
    color_target.store_op = SDL_GPU_STOREOP_STORE;
    color_target.cycle = false;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color_target, 1u, nullptr);
    SDL_GPUGraphicsPipeline* pipe = pipeline_none_;
    if (batch_blend_ == BlendMode::Blend) pipe = pipeline_blend_;
    else if (batch_blend_ == BlendMode::Add) pipe = pipeline_add_;

    SDL_BindGPUGraphicsPipeline(pass, pipe);
    SDL_SetGPUViewport(pass, &vp);
    SDL_SetGPUScissor(pass, &scissor);

    const Uniforms u{static_cast<float>(proj_w), static_cast<float>(proj_h), 1.0f, 0.0f};
    SDL_PushGPUVertexUniformData(cmd, 0u, &u, static_cast<Uint32>(sizeof(u)));

    SDL_GPUBufferBinding vbind{};
    vbind.buffer = vertex_buf_;
    vbind.offset = 0u;
    SDL_BindGPUVertexBuffers(pass, 0u, &vbind, 1u);

    SDL_GPUTextureSamplerBinding tbind{};
    tbind.texture = batch_tex_ != nullptr ? batch_tex_ : white_tex_;
    tbind.sampler = batch_scale_ == ScaleMode::Linear ? sampler_linear_ : sampler_nearest_;
    SDL_BindGPUFragmentSamplers(pass, 0u, &tbind, 1u);

    SDL_DrawGPUPrimitives(pass, static_cast<Uint32>(batch_.size()), 1u, 0u, 0u);
    SDL_EndGPURenderPass(pass);
    SDL_SubmitGPUCommandBuffer(cmd);

    batch_.clear();
}

void SdlGpu2dBackend::push_quad(SDL_GPUTexture* tex, BlendMode blend, ScaleMode scale,
                                float x0, float y0, float x1, float y1,
                                float u0, float v0, float u1, float v1,
                                Color4u8 color) {
    if (device_ == nullptr) return;
    if (tex == white_tex_ && color.a == 255u && blend == BlendMode::None) {
        blend = BlendMode::Blend;
    }
    if (!batch_.empty() &&
        (batch_tex_ != tex || batch_blend_ != blend || batch_scale_ != scale || batch_.size() + 6u > kMaxGpuBatchVerts)) {
        flush();
    }
    batch_tex_ = tex;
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

void SdlGpu2dBackend::clear(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (device_ == nullptr) return;
    batch_.clear();
    int32_t target_w = 0;
    int32_t target_h = 0;
    SDL_GPUTexture* target_tex = active_color_target(target_w, target_h);
    if (target_tex == nullptr) return;

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) return;

    SDL_GPUColorTargetInfo color_target{};
    color_target.texture = target_tex;
    color_target.clear_color = SDL_FColor{
        static_cast<float>(r) / 255.0f,
        static_cast<float>(g) / 255.0f,
        static_cast<float>(b) / 255.0f,
        static_cast<float>(a) / 255.0f,
    };
    color_target.load_op = SDL_GPU_LOADOP_CLEAR;
    color_target.store_op = SDL_GPU_STOREOP_STORE;
    color_target.cycle = false;

    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &color_target, 1u, nullptr);
    SDL_EndGPURenderPass(pass);
    SDL_SubmitGPUCommandBuffer(cmd);
}

void SdlGpu2dBackend::fill_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) {
    fill_rect_offset(rect, 0.0f, 0.0f, color, blend);
}

void SdlGpu2dBackend::fill_rect_offset(const SDL_Rect& rect, float dx, float dy, Color4u8 color, BlendMode blend) {
    if (rect.w <= 0 || rect.h <= 0) return;
    const float x0 = static_cast<float>(rect.x) + dx;
    const float y0 = static_cast<float>(rect.y) + dy;
    push_quad(white_tex_, blend, ScaleMode::Nearest,
              x0, y0, x0 + static_cast<float>(rect.w), y0 + static_cast<float>(rect.h),
              0.0f, 0.0f, 1.0f, 1.0f, color);
}

void SdlGpu2dBackend::draw_rect(const SDL_Rect& rect, Color4u8 color, BlendMode blend) {
    if (rect.w <= 0 || rect.h <= 0) return;
    if (rect.w == 1 || rect.h == 1) {
        fill_rect(rect, color, blend);
        return;
    }
    fill_rect(SDL_Rect{rect.x, rect.y, rect.w, 1}, color, blend);
    fill_rect(SDL_Rect{rect.x, rect.y + rect.h - 1, rect.w, 1}, color, blend);
    if (rect.h > 2) {
        fill_rect(SDL_Rect{rect.x, rect.y + 1, 1, rect.h - 2}, color, blend);
        fill_rect(SDL_Rect{rect.x + rect.w - 1, rect.y + 1, 1, rect.h - 2}, color, blend);
    }
}

void SdlGpu2dBackend::draw_point(int32_t x, int32_t y, Color4u8 color, BlendMode blend) {
    fill_rect(SDL_Rect{x, y, 1, 1}, color, blend);
}

void SdlGpu2dBackend::draw_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2, Color4u8 color, BlendMode blend) {
    if (y1 == y2) {
        const int32_t lo = std::min(x1, x2);
        const int32_t hi = std::max(x1, x2);
        fill_rect(SDL_Rect{lo, y1, hi - lo + 1, 1}, color, blend);
        return;
    }
    if (x1 == x2) {
        const int32_t lo = std::min(y1, y2);
        const int32_t hi = std::max(y1, y2);
        fill_rect(SDL_Rect{x1, lo, 1, hi - lo + 1}, color, blend);
        return;
    }
    const int32_t dx = std::abs(x2 - x1);
    const int32_t dy = -std::abs(y2 - y1);
    const int32_t sx = x1 < x2 ? 1 : -1;
    const int32_t sy = y1 < y2 ? 1 : -1;
    int32_t err = dx + dy;
    int32_t x = x1;
    int32_t y = y1;
    while (true) {
        draw_point(x, y, color, blend);
        if (x == x2 && y == y2) break;
        const int32_t e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y += sy;
        }
    }
}

void SdlGpu2dBackend::copy(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst) {
    if (dst == nullptr) {
        copy_f(tex, src, nullptr);
        return;
    }
    const SDL_FRect fd{
        static_cast<float>(dst->x),
        static_cast<float>(dst->y),
        static_cast<float>(dst->w),
        static_cast<float>(dst->h),
    };
    copy_f(tex, src, &fd);
}

void SdlGpu2dBackend::copy_f(TextureHandle tex, const SDL_Rect* src, const SDL_FRect* dst) {
    if (device_ == nullptr) return;
    GpuTexture* t = find_texture(tex);
    if (t == nullptr || t->gpu_tex == nullptr || t->w <= 0 || t->h <= 0) return;

    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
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
        int32_t target_w = 0;
        int32_t target_h = 0;
        if (GpuTexture* cur = find_texture(current_target_)) {
            target_w = cur->w;
            target_h = cur->h;
        } else if (logical_w_ > 0 && logical_h_ > 0) {
            target_w = logical_w_;
            target_h = logical_h_;
        } else {
            get_output_size(target_w, target_h);
        }
        x1 = static_cast<float>(target_w);
        y1 = static_cast<float>(target_h);
    }

    push_quad(t->gpu_tex, t->blend, t->scale, x0, y0, x1, y1, u0, v0, u1, v1,
              Color4u8{t->r, t->g, t->b, t->a});
}

bool SdlGpu2dBackend::read_pixels_rgba(const SDL_Rect* area, uint8_t* out_rgba, int32_t pitch) {
    if (device_ == nullptr || out_rgba == nullptr) return false;
    flush();

    int32_t cur_w = 0;
    int32_t cur_h = 0;
    SDL_GPUTexture* src_tex = active_color_target(cur_w, cur_h);
    if (src_tex == nullptr || cur_w <= 0 || cur_h <= 0) return false;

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
    const size_t total_bytes = row_bytes * static_cast<size_t>(r.h);

    SDL_GPUTransferBufferCreateInfo xinfo{};
    xinfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    xinfo.size = static_cast<Uint32>(total_bytes);
    SDL_GPUTransferBuffer* xfer = SDL_CreateGPUTransferBuffer(device_, &xinfo);
    if (xfer == nullptr) {
        last_error_ = std::string("SDL_CreateGPUTransferBuffer(download) failed: ") + SDL_GetError();
        return false;
    }

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) {
        last_error_ = std::string("SDL_AcquireGPUCommandBuffer(download) failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion sreg{};
    sreg.texture = src_tex;
    sreg.x = static_cast<Uint32>(r.x);
    sreg.y = static_cast<Uint32>(r.y);
    sreg.w = static_cast<Uint32>(r.w);
    sreg.h = static_cast<Uint32>(r.h);
    sreg.d = 1u;

    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = xfer;
    dst.offset = 0u;
    dst.pixels_per_row = static_cast<Uint32>(r.w);
    dst.rows_per_layer = static_cast<Uint32>(r.h);

    SDL_DownloadFromGPUTexture(copy, &sreg, &dst);
    SDL_EndGPUCopyPass(copy);

    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (fence == nullptr) {
        last_error_ = std::string("SDL_SubmitGPUCommandBufferAndAcquireFence failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }
    const bool waited = SDL_WaitForGPUFences(device_, true, &fence, 1u);
    SDL_ReleaseGPUFence(device_, fence);
    if (!waited) {
        last_error_ = std::string("SDL_WaitForGPUFences failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }

    const void* mapped = SDL_MapGPUTransferBuffer(device_, xfer, false);
    if (mapped == nullptr) {
        last_error_ = std::string("SDL_MapGPUTransferBuffer(download) failed: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, xfer);
        return false;
    }
    const uint8_t* src_bytes = static_cast<const uint8_t*>(mapped);
    if (static_cast<size_t>(pitch) == row_bytes) {
        std::memcpy(out_rgba, src_bytes, total_bytes);
    } else {
        for (int32_t row = 0; row < r.h; ++row) {
            std::memcpy(out_rgba + static_cast<size_t>(row) * static_cast<size_t>(pitch),
                        src_bytes + static_cast<size_t>(row) * row_bytes,
                        row_bytes);
        }
    }
    SDL_UnmapGPUTransferBuffer(device_, xfer);
    SDL_ReleaseGPUTransferBuffer(device_, xfer);
    return true;
}

bool SdlGpu2dBackend::set_swap_interval(int32_t interval) {
    if (device_ == nullptr || window_ == nullptr || !window_claimed_) return false;
    const SDL_GPUPresentMode desired =
        (interval <= 0 && SDL_WindowSupportsGPUPresentMode(device_, window_, SDL_GPU_PRESENTMODE_IMMEDIATE))
            ? SDL_GPU_PRESENTMODE_IMMEDIATE
            : SDL_GPU_PRESENTMODE_VSYNC;
    const bool ok = SDL_SetGPUSwapchainParameters(device_, window_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, desired);
    if (ok) {
        swap_interval_ = (desired == SDL_GPU_PRESENTMODE_IMMEDIATE) ? 0 : 1;
    }
    return ok;
}

void SdlGpu2dBackend::present() {
    if (device_ == nullptr || window_ == nullptr || !window_claimed_) return;
    flush();
    if (!ensure_canvas_texture()) return;

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (cmd == nullptr) return;

    SDL_GPUTexture* swapchain_tex = nullptr;
    Uint32 sw = 0u;
    Uint32 sh = 0u;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &swapchain_tex, &sw, &sh)) {
        SDL_CancelGPUCommandBuffer(cmd);
        return;
    }
    if (swapchain_tex != nullptr && sw > 0u && sh > 0u) {
        SDL_GPUBlitInfo blit{};
        blit.source.texture = canvas_tex_;
        blit.source.w = static_cast<Uint32>(canvas_w_);
        blit.source.h = static_cast<Uint32>(canvas_h_);
        blit.destination.texture = swapchain_tex;
        blit.destination.w = sw;
        blit.destination.h = sh;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
        blit.filter = SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(cmd, &blit);
    }

    if (present_sync_) {
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (fence != nullptr) {
            SDL_WaitForGPUFences(device_, true, &fence, 1u);
            SDL_ReleaseGPUFence(device_, fence);
        }
        present_sync_ = false;
    } else {
        SDL_SubmitGPUCommandBuffer(cmd);
    }
}

}  // namespace ants::app
