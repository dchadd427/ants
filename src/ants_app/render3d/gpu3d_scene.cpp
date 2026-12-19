// Epic #339 Stage 2 Milestone B: SDL_GPU 3D scene renderer (see include/ants_app/render3d/gpu3d_scene.hpp).

#include "ants_app/render3d/gpu3d_scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace ants::app::render3d::gpu {

namespace {

constexpr uint32_t kMaxGridCells = 1024u;

void set4(float* dst, float x, float y, float z, float w) noexcept {
    dst[0] = x;
    dst[1] = y;
    dst[2] = z;
    dst[3] = w;
}

Vec3f normalized(const Vec3f& v) noexcept {
    const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len <= 1e-12f) return Vec3f{0.0f, 1.0f, 0.0f};
    return Vec3f{v.x / len, v.y / len, v.z / len};
}

uint32_t next_pow2(uint32_t v) noexcept {
    uint32_t p = 1u;
    while (p < v && p < 0x80000000u) p <<= 1u;
    return p;
}

SDL_GPUVertexBufferDescription vb_desc(uint32_t slot, uint32_t pitch, bool per_instance) noexcept {
    SDL_GPUVertexBufferDescription d{};
    d.slot = slot;
    d.pitch = pitch;
    d.input_rate = per_instance ? SDL_GPU_VERTEXINPUTRATE_INSTANCE : SDL_GPU_VERTEXINPUTRATE_VERTEX;
    d.instance_step_rate = 0u;
    return d;
}

SDL_GPUVertexAttribute attr(uint32_t location, uint32_t slot, SDL_GPUVertexElementFormat fmt, size_t offset) noexcept {
    SDL_GPUVertexAttribute a{};
    a.location = location;
    a.buffer_slot = slot;
    a.format = fmt;
    a.offset = static_cast<uint32_t>(offset);
    return a;
}

}  // namespace

Gpu3DSceneRenderer::~Gpu3DSceneRenderer() {
    shutdown();
}

uint32_t Gpu3DSceneRenderer::pipeline_count() const noexcept {
    const GpuPipeline* all[] = {&sky_pso_, &terrain_pso_, &terrain_shadow_pso_, &model_pso_, &model_shadow_pso_,
                                &water_pso_, &disc_pso_, &billboard_alpha_pso_, &billboard_add_pso_,
                                &beam_pso_, &composite_easu_pso_, &composite_blit_pso_};
    uint32_t n = 0u;
    for (const GpuPipeline* p : all) n += (*p) ? 1u : 0u;
    return n;
}

std::vector<float> Gpu3DSceneRenderer::make_terrain_grid_vertices(uint32_t cells) {
    const uint32_t c = std::clamp<uint32_t>(cells, 1u, kMaxGridCells);
    std::vector<float> v;
    v.reserve(static_cast<size_t>(c + 1u) * static_cast<size_t>(c + 1u) * 2u);
    for (uint32_t z = 0; z <= c; ++z) {
        for (uint32_t x = 0; x <= c; ++x) {
            v.push_back(static_cast<float>(x));
            v.push_back(static_cast<float>(z));
        }
    }
    return v;
}

std::vector<uint32_t> Gpu3DSceneRenderer::make_terrain_grid_indices(uint32_t cells) {
    const uint32_t c = std::clamp<uint32_t>(cells, 1u, kMaxGridCells);
    std::vector<uint32_t> idx;
    idx.reserve(static_cast<size_t>(c) * static_cast<size_t>(c) * 6u);
    const uint32_t row = c + 1u;
    for (uint32_t z = 0; z < c; ++z) {
        for (uint32_t x = 0; x < c; ++x) {
            const uint32_t i0 = z * row + x;
            const uint32_t i1 = i0 + 1u;
            const uint32_t i2 = i0 + row;
            const uint32_t i3 = i2 + 1u;
            idx.insert(idx.end(), {i0, i2, i1, i1, i2, i3});
        }
    }
    return idx;
}

std::vector<float> Gpu3DSceneRenderer::make_beam_ribbon_vertices(uint32_t segments) {
    const uint32_t n = std::max<uint32_t>(segments, 1u);
    std::vector<float> v;
    v.reserve(static_cast<size_t>(n) * 12u);
    for (uint32_t i = 0; i < n; ++i) {
        const float t0 = static_cast<float>(i) / static_cast<float>(n);
        const float t1 = static_cast<float>(i + 1u) / static_cast<float>(n);
        v.insert(v.end(), {t0, -1.0f, t1, -1.0f, t1, 1.0f, t0, -1.0f, t1, 1.0f, t0, 1.0f});
    }
    return v;
}

Gpu3DFrameVS Gpu3DSceneRenderer::pack_frame_vs(const Gpu3DFrame& frame, const Mat4f& light_view_proj, float pose_w,
                                               float pose_rows, uint32_t height_w, uint32_t height_h) noexcept {
    Gpu3DFrameVS vs{};
    vs.view_proj = frame.view_proj;
    vs.light_view_proj = light_view_proj;
    set4(vs.eye_time, frame.eye.x, frame.eye.y, frame.eye.z, frame.time_sec);
    set4(vs.cam_right, frame.cam_right.x, frame.cam_right.y, frame.cam_right.z, std::max(frame.terrain.map_w_tiles, 1.0f));
    set4(vs.cam_up, frame.cam_up.x, frame.cam_up.y, frame.cam_up.z, std::max(frame.terrain.map_h_tiles, 1.0f));
    const uint32_t cells = std::clamp<uint32_t>(frame.terrain.grid_cells, 1u, kMaxGridCells);
    set4(vs.terrain, frame.terrain.height_scale, static_cast<float>(cells),
         1.0f / static_cast<float>(std::max<uint32_t>(height_w, 1u)),
         1.0f / static_cast<float>(std::max<uint32_t>(height_h, 1u)));
    if (pose_w >= 1.0f && pose_rows >= 1.0f) {
        set4(vs.pose, pose_w, pose_rows, 1.0f / pose_w, 1.0f / pose_rows);
    } else {
        set4(vs.pose, 1.0f, 0.0f, 1.0f, 1.0f);
    }
    set4(vs.world, std::max(frame.terrain.surround_margin, 0.0f), frame.terrain.volcano ? 2.0f : (frame.terrain.is_canyon ? 1.0f : 0.0f),
         frame.terrain.water_surface, frame.terrain.lift);
    return vs;
}

Gpu3DFrameFS Gpu3DSceneRenderer::pack_frame_fs(const Gpu3DFrame& frame) noexcept {
    Gpu3DFrameFS fs{};
    const Gpu3DLighting& l = frame.light;
    const Vec3f kd = normalized(l.dir_to_light);
    set4(fs.key_dir, kd.x, kd.y, kd.z, std::clamp(l.shadow_strength, 0.0f, 1.0f));
    set4(fs.key_color, l.key_color.x, l.key_color.y, l.key_color.z, 1.0f / static_cast<float>(kShadowMapSize));
    set4(fs.sky_color, l.sky_color.x, l.sky_color.y, l.sky_color.z, frame.shadows ? 1.0f : 0.0f);
    set4(fs.ground_color, l.ground_color.x, l.ground_color.y, l.ground_color.z, frame.terrain.lift);
    set4(fs.fog_color, l.fog_color.x, l.fog_color.y, l.fog_color.z, std::max(l.fog_density, 0.0f));
    set4(fs.eye_pos, frame.eye.x, frame.eye.y, frame.eye.z, frame.terrain.water_level);
    set4(fs.scene, std::max(frame.terrain.height_scale, 1e-3f), frame.time_sec,
         std::max(frame.terrain.map_w_tiles, 1.0f), std::max(frame.terrain.map_h_tiles, 1.0f));
    for (size_t i = 0; i < 4u; ++i) {
        set4(fs.team_colors[i], frame.team_colors[i].x, frame.team_colors[i].y, frame.team_colors[i].z, 1.0f);
    }
    for (size_t i = 0; i < 8u; ++i) {
        set4(fs.materials[i], frame.materials[i].x, frame.materials[i].y, frame.materials[i].z, frame.materials[i].w);
    }
    set4(fs.environment, frame.terrain.photos ? 1.0f : 0.0f, frame.cam_up.y, 0.0f, 0.0f);
    set4(fs.world_fs, std::max(frame.terrain.surround_margin, 0.0f), frame.terrain.volcano ? 2.0f : (frame.terrain.is_canyon ? 1.0f : 0.0f),
         frame.terrain.water_surface, std::clamp(frame.terrain.hyper_fx, 0.0f, 1.0f));
    return fs;
}

bool Gpu3DSceneRenderer::init(Gpu3DDevice& device, SDL_GPUTextureFormat composite_format) {
    shutdown();
    if (!device.valid()) {
        last_error_ = "Gpu3DSceneRenderer::init: device is not initialised";
        return false;
    }
    device_ = &device;
    composite_format_ = composite_format;
    const SDL_GPUTextureFormat depth = device.depth_format();

    auto fail = [&](const char* what) {
        last_error_ = std::string(what) + ": " + device.last_error();
        shutdown();
        return false;
    };

    point_clamp_ = device.create_sampler(GpuSamplerKind::PointClamp);
    linear_clamp_ = device.create_sampler(GpuSamplerKind::LinearClamp);
    linear_repeat_ = device.create_sampler(GpuSamplerKind::LinearRepeat);
    shadow_cmp_ = device.create_sampler(GpuSamplerKind::ShadowCompare);
    if (!point_clamp_ || !linear_clamp_ || !linear_repeat_ || !shadow_cmp_) return fail("samplers");

    {
        Gpu3DPipelineDesc d{};
        d.vs = Gpu3DShaderId::FullscreenVs;
        d.ps = Gpu3DShaderId::SkyPs;
        d.color_format = hdr_format_;
        d.depth_format = depth;
        d.depth_test = d.depth_write = false;
        d.name = "gpu3d_sky";
        sky_pso_ = device.create_pipeline(d);
        if (!sky_pso_) return fail("sky pipeline");
    }

    // --- Terrain ---------------------------------------------------------------------------------
    {
        const SDL_GPUVertexBufferDescription vbs[] = {vb_desc(0u, 8u, false)};
        const SDL_GPUVertexAttribute attrs[] = {attr(0u, 0u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0u)};
        Gpu3DPipelineDesc d{};
        d.vertex_buffers = vbs;
        d.num_vertex_buffers = 1u;
        d.vertex_attributes = attrs;
        d.num_vertex_attributes = 1u;
        d.vs = Gpu3DShaderId::TerrainVs;
        d.ps = Gpu3DShaderId::TerrainPs;
        d.color_format = hdr_format_;
        d.depth_format = depth;
        d.name = "gpu3d_terrain";
        terrain_pso_ = device.create_pipeline(d);
        if (!terrain_pso_) return fail("terrain pipeline");

        d.vs = Gpu3DShaderId::TerrainShadowVs;
        d.ps = Gpu3DShaderId::DepthOnlyPs;
        d.color_format = SDL_GPU_TEXTUREFORMAT_INVALID;
        d.depth_bias = true;
        d.depth_bias_constant = 1.0f;
        d.depth_bias_slope = 1.75f;
        d.name = "gpu3d_terrain_shadow";
        terrain_shadow_pso_ = device.create_pipeline(d);
        if (!terrain_shadow_pso_) return fail("terrain shadow pipeline");
    }

    // --- Instanced PBR models --------------------------------------------------------------------
    {
        const SDL_GPUVertexBufferDescription vbs[] = {
            vb_desc(0u, static_cast<uint32_t>(sizeof(Gpu3DModelVertex)), false),
            vb_desc(1u, static_cast<uint32_t>(sizeof(Gpu3DModelInstance)), true)};
        const SDL_GPUVertexAttribute attrs[] = {
            attr(0u, 0u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Gpu3DModelVertex, pos)),
            attr(1u, 0u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Gpu3DModelVertex, normal)),
            attr(2u, 0u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Gpu3DModelVertex, uv)),
            attr(3u, 0u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Gpu3DModelVertex, color)),
            attr(4u, 0u, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4, offsetof(Gpu3DModelVertex, meta)),
            attr(5u, 1u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Gpu3DModelInstance, pos_yaw)),
            attr(6u, 1u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Gpu3DModelInstance, anim_scale)),
            attr(7u, 1u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Gpu3DModelInstance, team_meta))};
        Gpu3DPipelineDesc d{};
        d.vertex_buffers = vbs;
        d.num_vertex_buffers = 2u;
        d.vertex_attributes = attrs;
        d.num_vertex_attributes = 8u;
        d.vs = Gpu3DShaderId::ModelVs;
        d.ps = Gpu3DShaderId::ModelPs;
        d.color_format = hdr_format_;
        d.depth_format = depth;
        d.name = "gpu3d_model";
        model_pso_ = device.create_pipeline(d);
        if (!model_pso_) return fail("model pipeline");

        d.vs = Gpu3DShaderId::ModelShadowVs;
        d.ps = Gpu3DShaderId::DepthOnlyPs;
        d.color_format = SDL_GPU_TEXTUREFORMAT_INVALID;
        d.depth_bias = true;
        d.depth_bias_constant = 1.0f;
        d.depth_bias_slope = 1.75f;
        d.name = "gpu3d_model_shadow";
        model_shadow_pso_ = device.create_pipeline(d);
        if (!model_shadow_pso_) return fail("model shadow pipeline");
    }

    // --- Water & VFX (corner slot 0 + three-float4 instance slot 1 share one layout) ----------------
    {
        const SDL_GPUVertexBufferDescription vbs[] = {vb_desc(0u, 8u, false), vb_desc(1u, 48u, true)};
        const SDL_GPUVertexAttribute attrs3[] = {attr(0u, 0u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0u),
                                                 attr(1u, 1u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0u),
                                                 attr(2u, 1u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16u),
                                                 attr(3u, 1u, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 32u)};
        const SDL_GPUVertexBufferDescription water_vbs[] = {
            vb_desc(0u, 8u, false), vb_desc(1u, static_cast<uint32_t>(sizeof(Gpu3DWaterRect)), true)};
        Gpu3DPipelineDesc d{};
        d.color_format = hdr_format_;
        d.depth_format = depth;
        d.depth_write = false;
        d.blend = GpuBlend::Alpha;

        d.vertex_buffers = water_vbs;
        d.num_vertex_buffers = 2u;
        d.vertex_attributes = attrs3;
        d.num_vertex_attributes = 3u;
        d.vs = Gpu3DShaderId::WaterVs;
        d.ps = Gpu3DShaderId::WaterPs;
        d.name = "gpu3d_water";
        water_pso_ = device.create_pipeline(d);
        if (!water_pso_) return fail("water pipeline");

        d.vertex_buffers = vbs;
        d.num_vertex_attributes = 4u;
        d.vs = Gpu3DShaderId::DiscVs;
        d.ps = Gpu3DShaderId::DiscPs;
        d.name = "gpu3d_disc";
        disc_pso_ = device.create_pipeline(d);
        if (!disc_pso_) return fail("disc pipeline");

        d.vs = Gpu3DShaderId::BillboardVs;
        d.ps = Gpu3DShaderId::BillboardPs;
        d.name = "gpu3d_billboard_alpha";
        billboard_alpha_pso_ = device.create_pipeline(d);
        if (!billboard_alpha_pso_) return fail("billboard alpha pipeline");

        d.blend = GpuBlend::Additive;
        d.name = "gpu3d_billboard_add";
        billboard_add_pso_ = device.create_pipeline(d);
        if (!billboard_add_pso_) return fail("billboard additive pipeline");

        d.vs = Gpu3DShaderId::BeamVs;
        d.ps = Gpu3DShaderId::BeamPs;
        d.name = "gpu3d_beam";
        beam_pso_ = device.create_pipeline(d);
        if (!beam_pso_) return fail("beam pipeline");
    }

    // --- Composite (fullscreen triangle, no vertex input) -----------------------------------------
    {
        Gpu3DPipelineDesc d{};
        d.vs = Gpu3DShaderId::FullscreenVs;
        d.ps = Gpu3DShaderId::CompositeEasuPs;
        d.color_format = composite_format_;
        d.depth_format = SDL_GPU_TEXTUREFORMAT_INVALID;
        d.name = "gpu3d_composite_easu";
        composite_easu_pso_ = device.create_pipeline(d);
        if (!composite_easu_pso_) return fail("composite EASU pipeline");
        d.ps = Gpu3DShaderId::CompositeBlitPs;
        d.name = "gpu3d_composite_blit";
        composite_blit_pso_ = device.create_pipeline(d);
        if (!composite_blit_pso_) return fail("composite blit pipeline");
    }

    // --- Shadow map, fallback textures, unit meshes ------------------------------------------------
    shadow_map_ = device.create_depth_target(kShadowMapSize, kShadowMapSize, true, "gpu3d_shadow_map");
    if (!shadow_map_) return fail("shadow map");

    {
        Gpu3DTextureDesc t{};
        t.format = SDL_GPU_TEXTUREFORMAT_R16_UNORM;
        t.name = "gpu3d_flat_height";
        flat_height_ = device.create_texture(t);
        const uint16_t zero = 0u;
        if (!flat_height_ || !device.upload_texture(flat_height_, 0u, &zero, sizeof(zero))) return fail("flat height");

        Gpu3DTextureDesc dm{};
        dm.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        dm.name = "gpu3d_default_mat";
        default_mat_ = device.create_texture(dm);
        const uint8_t zeros[4] = {0u, 0u, 0u, 0u};
        if (!default_mat_ || !device.upload_texture(default_mat_, 0u, zeros, sizeof(zeros))) return fail("default mat");

        t.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
        t.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
        t.layers = 8u;
        t.name = "gpu3d_white_array";
        white_array_ = device.create_texture(t);
        const uint8_t white[4] = {255u, 255u, 255u, 255u};
        if (!white_array_) return fail("white array");
        for (uint32_t layer = 0; layer < 8u; ++layer) {
            if (!device.upload_texture(white_array_, layer, white, sizeof(white))) return fail("white array upload");
        }

        Gpu3DTextureDesc p{};
        p.format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
        p.width = 3u;
        p.height = 1u;
        p.name = "gpu3d_identity_pose";
        identity_pose_ = device.create_texture(p);
        const float rows[12] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        if (!identity_pose_ || !device.upload_texture(identity_pose_, 0u, rows, sizeof(rows))) return fail("identity pose");
    }

    {
        const float q01[12] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
        const float q11[12] = {-1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, -1.0f, 1.0f};
        quad01_vb_ = device.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(q01), "gpu3d_quad01");
        quad11_vb_ = device.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, sizeof(q11), "gpu3d_quad11");
        if (!quad01_vb_ || !quad11_vb_ || !device.upload_buffer(quad01_vb_, q01, sizeof(q01)) ||
            !device.upload_buffer(quad11_vb_, q11, sizeof(q11))) {
            return fail("unit quads");
        }
        const std::vector<float> beam = make_beam_ribbon_vertices(kBeamSegments);
        const uint32_t beam_bytes = static_cast<uint32_t>(beam.size() * sizeof(float));
        beam_vb_ = device.create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, beam_bytes, "gpu3d_beam_ribbon");
        if (!beam_vb_ || !device.upload_buffer(beam_vb_, beam.data(), beam_bytes)) return fail("beam ribbon");
        beam_vertex_count_ = static_cast<uint32_t>(beam.size() / 2u);
    }

    last_error_.clear();
    return true;
}

void Gpu3DSceneRenderer::shutdown() {
    if (device_ != nullptr) device_->wait_idle();
    sky_pso_.reset();
    terrain_pso_.reset();
    terrain_shadow_pso_.reset();
    model_pso_.reset();
    model_shadow_pso_.reset();
    water_pso_.reset();
    disc_pso_.reset();
    billboard_alpha_pso_.reset();
    billboard_add_pso_.reset();
    beam_pso_.reset();
    composite_easu_pso_.reset();
    composite_blit_pso_.reset();
    point_clamp_.reset();
    linear_clamp_.reset();
    linear_repeat_.reset();
    shadow_cmp_.reset();
    shadow_map_.reset();
    scene_color_.reset();
    scene_depth_.reset();
    flat_height_.reset();
    default_mat_.reset();
    white_array_.reset();
    identity_pose_.reset();
    quad01_vb_.reset();
    quad11_vb_.reset();
    beam_vb_.reset();
    grid_vb_.reset();
    grid_ib_.reset();
    water_inst_.reset();
    billboard_inst_.reset();
    disc_inst_.reset();
    beam_inst_.reset();
    target_w_ = 0;
    target_h_ = 0;
    grid_cells_ = 0u;
    grid_index_count_ = 0u;
    beam_vertex_count_ = 0u;
    device_ = nullptr;
}

bool Gpu3DSceneRenderer::ensure_targets(int32_t w, int32_t h) {
    if (scene_color_ && scene_depth_ && target_w_ == w && target_h_ == h) return true;
    scene_color_.reset();
    scene_depth_.reset();
    Gpu3DTextureDesc c{};
    c.format = hdr_format_;
    c.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    c.width = static_cast<uint32_t>(w);
    c.height = static_cast<uint32_t>(h);
    c.name = "gpu3d_scene_hdr";
    scene_color_ = device_->create_texture(c);
    scene_depth_ = device_->create_depth_target(c.width, c.height, false, "gpu3d_scene_depth");
    if (!scene_color_ || !scene_depth_) {
        last_error_ = "scene targets: " + device_->last_error();
        scene_color_.reset();
        scene_depth_.reset();
        target_w_ = 0;
        target_h_ = 0;
        return false;
    }
    target_w_ = w;
    target_h_ = h;
    return true;
}

bool Gpu3DSceneRenderer::ensure_terrain_grid(uint32_t cells) {
    const uint32_t c = std::clamp<uint32_t>(cells, 1u, kMaxGridCells);
    if (grid_vb_ && grid_ib_ && grid_cells_ == c) return true;
    const std::vector<float> verts = make_terrain_grid_vertices(c);
    const std::vector<uint32_t> idx = make_terrain_grid_indices(c);
    const uint32_t vb_bytes = static_cast<uint32_t>(verts.size() * sizeof(float));
    const uint32_t ib_bytes = static_cast<uint32_t>(idx.size() * sizeof(uint32_t));
    grid_vb_ = device_->create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, vb_bytes, "gpu3d_terrain_grid_vb");
    grid_ib_ = device_->create_buffer(SDL_GPU_BUFFERUSAGE_INDEX, ib_bytes, "gpu3d_terrain_grid_ib");
    if (!grid_vb_ || !grid_ib_ || !device_->upload_buffer(grid_vb_, verts.data(), vb_bytes) ||
        !device_->upload_buffer(grid_ib_, idx.data(), ib_bytes)) {
        last_error_ = "terrain grid: " + device_->last_error();
        grid_vb_.reset();
        grid_ib_.reset();
        grid_cells_ = 0u;
        return false;
    }
    grid_cells_ = c;
    grid_index_count_ = static_cast<uint32_t>(idx.size());
    return true;
}

bool Gpu3DSceneRenderer::ensure_dynamic(GpuBuffer& buf, uint32_t bytes, const char* name) {
    if (bytes == 0u) return true;
    if (buf && buf.size() >= bytes) return true;
    // Released buffers stay alive inside SDL_GPU until in-flight command buffers finish with them.
    buf = device_->create_buffer(SDL_GPU_BUFFERUSAGE_VERTEX, next_pow2(std::max<uint32_t>(bytes, 4096u)), name);
    return static_cast<bool>(buf);
}

bool Gpu3DSceneRenderer::render(Gpu3DContext& ctx, const Gpu3DFrame& frame, const Gpu3DCompositeTarget& target) {
    stats_ = Gpu3DSceneStats{};
    if (device_ == nullptr || !ctx.recording() || ctx.in_pass() || target.texture == nullptr || target.tex_w <= 0 ||
        target.tex_h <= 0) {
        last_error_ = "Gpu3DSceneRenderer::render: renderer, context or target not ready";
        return false;
    }
    SDL_Rect dst = target.dst;
    if (dst.w <= 0 || dst.h <= 0) dst = SDL_Rect{0, 0, target.tex_w, target.tex_h};
    const RenderScalePlan plan = plan_render_scale(dst.w, dst.h, frame.render_scale);
    if (!ensure_targets(plan.render_w, plan.render_h) || !ensure_terrain_grid(frame.terrain.grid_cells)) return false;
    stats_.render_w = plan.render_w;
    stats_.render_h = plan.render_h;
    stats_.upscaled = plan.upscale;

    // 1. Per-frame instance uploads (one staging copy pass, flushed by the first render pass).
    std::vector<Gpu3DBillboard> billboards;
    billboards.reserve(frame.billboards.size());
    for (const Gpu3DBillboard& b : frame.billboards) {
        if (b.anim[1] < 0.5f) billboards.push_back(b);
    }
    const uint32_t alpha_billboards = static_cast<uint32_t>(billboards.size());
    for (const Gpu3DBillboard& b : frame.billboards) {
        if (b.anim[1] >= 0.5f) billboards.push_back(b);
    }
    auto stage = [&](GpuBuffer& buf, const void* data, size_t count, size_t stride, const char* name) -> bool {
        if (count == 0u) return true;
        const uint32_t bytes = static_cast<uint32_t>(count * stride);
        return ensure_dynamic(buf, bytes, name) && ctx.upload(buf, data, bytes);
    };
    if (!stage(water_inst_, frame.water.data(), frame.water.size(), sizeof(Gpu3DWaterRect), "gpu3d_water_inst") ||
        !stage(billboard_inst_, billboards.data(), billboards.size(), sizeof(Gpu3DBillboard), "gpu3d_billboard_inst") ||
        !stage(disc_inst_, frame.discs.data(), frame.discs.size(), sizeof(Gpu3DDisc), "gpu3d_disc_inst") ||
        !stage(beam_inst_, frame.beams.data(), frame.beams.size(), sizeof(Gpu3DBeam), "gpu3d_beam_inst")) {
        last_error_ = "instance upload: " + device_->last_error();
        return false;
    }

    const Mat4f light_vp = directional_light_view_proj(frame.light.dir_to_light, frame.shadow_center, frame.shadow_radius);
    const GpuTexture& height = (frame.terrain.height_tex != nullptr && *frame.terrain.height_tex) ? *frame.terrain.height_tex
                                                                                                 : flat_height_;
    const GpuTexture& mat_tex =
        (frame.terrain.material_tex != nullptr && *frame.terrain.material_tex) ? *frame.terrain.material_tex : default_mat_;
    const GpuTexture& terrain_albedo =
        (frame.terrain.albedo_array != nullptr && *frame.terrain.albedo_array) ? *frame.terrain.albedo_array : white_array_;
    const Gpu3DFrameVS base_vs = pack_frame_vs(frame, light_vp, 0.0f, 0.0f, height.width(), height.height());
    const Gpu3DFrameFS fs = pack_frame_fs(frame);
    constexpr uint32_t kVsSize = static_cast<uint32_t>(sizeof(Gpu3DFrameVS));
    constexpr uint32_t kFsSize = static_cast<uint32_t>(sizeof(Gpu3DFrameFS));

    auto batch_ok = [](const Gpu3DModelBatch& b) {
        return b.vertices != nullptr && *b.vertices && b.indices != nullptr && *b.indices && b.instances != nullptr &&
               *b.instances && b.index_count > 0u && b.instance_count > 0u;
    };
    const auto* photos = frame.terrain.photos;
    const auto garden = photos ? photos->garden.get() : mat_tex.get();
    const auto bind_photos = [&](uint32_t slot) {
        ctx.bind_fragment_texture(slot, photos ? photos->albedo.get() : white_array_.get(), linear_repeat_);
        ctx.bind_fragment_texture(slot + 1u, photos ? photos->normal.get() : white_array_.get(), linear_repeat_);
        ctx.bind_fragment_texture(slot + 2u, photos ? photos->rh.get() : white_array_.get(), linear_repeat_);
        ctx.bind_fragment_texture(slot + 3u, garden, linear_repeat_);
    };
    auto draw_models = [&](bool shadow_pass) {
        ctx.bind_pipeline(shadow_pass ? model_shadow_pso_ : model_pso_);
        const uint8_t first_layer = 0u;
        const uint8_t last_layer = shadow_pass ? 0u : static_cast<uint8_t>(Gpu3DModelLayer::Count) - 1u;
        for (uint8_t pass_layer = first_layer; pass_layer <= last_layer; ++pass_layer) {
            for (uint32_t i = 0; i < frame.model_count; ++i) {
                const Gpu3DModelBatch& b = frame.models[i];
                if (!batch_ok(b) || (shadow_pass && !b.casts_shadow)) continue;
                if (!shadow_pass && static_cast<uint8_t>(b.layer) != pass_layer) continue;
                const bool posed = b.pose_tex != nullptr && *b.pose_tex && b.pose_rows > 0u;
                const Gpu3DFrameVS vs =
                    posed ? pack_frame_vs(frame, light_vp, static_cast<float>(b.pose_tex->width()),
                                          static_cast<float>(std::min(b.pose_rows, b.pose_tex->height())), height.width(),
                                          height.height())
                          : base_vs;
                ctx.push_vertex_uniforms(0u, &vs, kVsSize);
                ctx.bind_vertex_texture(0u, posed ? b.pose_tex->get() : identity_pose_.get(), point_clamp_);
                if (!shadow_pass) {
                    ctx.bind_fragment_texture(0u, shadow_map_.get(), shadow_cmp_);
                    const GpuTexture& alb = (b.albedo_array != nullptr && *b.albedo_array) ? *b.albedo_array : white_array_;
                    ctx.bind_fragment_texture(1u, alb.get(), linear_repeat_);
                    bind_photos(2u);
                }
                ctx.bind_vertex_buffer(0u, *b.vertices);
                ctx.bind_vertex_buffer(1u, *b.instances);
                ctx.bind_index_buffer(*b.indices, b.index32);
                ctx.draw_indexed(b.index_count, b.instance_count);
            }
        }
    };
    auto draw_terrain = [&](bool shadow_pass) {
        ctx.bind_pipeline(shadow_pass ? terrain_shadow_pso_ : terrain_pso_);
        ctx.push_vertex_uniforms(0u, &base_vs, kVsSize);
        ctx.bind_vertex_texture(0u, height.get(), linear_clamp_);
        ctx.bind_vertex_texture(1u, mat_tex.get(), linear_clamp_);
        if (!shadow_pass) {
            ctx.bind_fragment_texture(0u, shadow_map_.get(), shadow_cmp_);
            ctx.bind_fragment_texture(1u, terrain_albedo.get(), linear_repeat_);
            bind_photos(3u);
            ctx.bind_fragment_texture(2u, mat_tex.get(), linear_clamp_);
        }
        ctx.bind_vertex_buffer(0u, grid_vb_);
        ctx.bind_index_buffer(grid_ib_, true);
        ctx.draw_indexed(grid_index_count_);
    };

    // 2. Directional shadow map.
    if (frame.shadows) {
        Gpu3DPassDesc sp{};
        sp.depth = shadow_map_.get();
        sp.clear_depth = true;
        sp.store_depth = true;
        if (!ctx.begin_pass(sp)) {
            last_error_ = std::string("shadow pass: ") + SDL_GetError();
            return false;
        }
        ctx.set_viewport(0.0f, 0.0f, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize));
        draw_terrain(true);
        draw_models(true);
        ctx.end_pass();
    }

    // 3. HDR scene pass at the render scale.
    {
        Gpu3DPassDesc p{};
        p.color = scene_color_.get();
        p.clear_color = true;
        p.clear_rgba = SDL_FColor{frame.light.clear_color.x, frame.light.clear_color.y, frame.light.clear_color.z, 1.0f};
        p.depth = scene_depth_.get();
        p.clear_depth = true;
        if (!ctx.begin_pass(p)) {
            last_error_ = std::string("scene pass: ") + SDL_GetError();
            return false;
        }
        ctx.set_viewport(0.0f, 0.0f, static_cast<float>(plan.render_w), static_cast<float>(plan.render_h));
        ctx.push_fragment_uniforms(0u, &fs, kFsSize);
        ctx.bind_pipeline(sky_pso_);
        ctx.bind_fragment_texture(0u, garden, linear_repeat_);
        ctx.draw(3u);
        draw_terrain(false);
        draw_models(false);

        ctx.push_vertex_uniforms(0u, &base_vs, kVsSize);
        if (!frame.water.empty()) {
            ctx.bind_pipeline(water_pso_);
            ctx.bind_fragment_texture(0u, shadow_map_.get(), shadow_cmp_);
            ctx.bind_fragment_texture(1u, height.get(), linear_clamp_);
            ctx.bind_fragment_texture(2u, mat_tex.get(), linear_clamp_);
            ctx.bind_vertex_buffer(0u, quad01_vb_);
            ctx.bind_vertex_buffer(1u, water_inst_);
            ctx.draw(6u, static_cast<uint32_t>(frame.water.size()));
        }
        if (!frame.discs.empty()) {
            ctx.bind_pipeline(disc_pso_);
            ctx.bind_vertex_buffer(0u, quad11_vb_);
            ctx.bind_vertex_buffer(1u, disc_inst_);
            ctx.draw(6u, static_cast<uint32_t>(frame.discs.size()));
        }
        const uint32_t add_billboards = static_cast<uint32_t>(billboards.size()) - alpha_billboards;
        if (alpha_billboards > 0u) {
            ctx.bind_pipeline(billboard_alpha_pso_);
            ctx.bind_vertex_buffer(0u, quad11_vb_);
            ctx.bind_vertex_buffer(1u, billboard_inst_);
            ctx.draw(6u, alpha_billboards);
        }
        if (add_billboards > 0u) {
            ctx.bind_pipeline(billboard_add_pso_);
            ctx.bind_vertex_buffer(0u, quad11_vb_);
            ctx.bind_vertex_buffer(1u, billboard_inst_,
                                   alpha_billboards * static_cast<uint32_t>(sizeof(Gpu3DBillboard)));
            ctx.draw(6u, add_billboards);
        }
        if (!frame.beams.empty()) {
            ctx.bind_pipeline(beam_pso_);
            ctx.bind_vertex_buffer(0u, beam_vb_);
            ctx.bind_vertex_buffer(1u, beam_inst_);
            ctx.draw(beam_vertex_count_, static_cast<uint32_t>(frame.beams.size()));
        }
        ctx.end_pass();
    }

    // 4. Composite (FSR 1 EASU+RCAS when upscaling, else a native blit) into the shared canvas.
    {
        Gpu3DPassDesc p{};
        p.color = target.texture;
        p.clear_color = target.clear;
        p.clear_rgba = SDL_FColor{0.0f, 0.0f, 0.0f, 1.0f};
        if (!ctx.begin_pass(p)) {
            last_error_ = std::string("composite pass: ") + SDL_GetError();
            return false;
        }
        ctx.set_viewport(static_cast<float>(dst.x), static_cast<float>(dst.y), static_cast<float>(dst.w),
                         static_cast<float>(dst.h));
        ctx.set_scissor(dst.x, dst.y, dst.w, dst.h);
        ctx.bind_pipeline(plan.upscale ? composite_easu_pso_ : composite_blit_pso_);
        Gpu3DCompositeFS cfs{};
        const float rw = static_cast<float>(plan.render_w);
        const float rh = static_cast<float>(plan.render_h);
        set4(cfs.src_size, rw, rh, 1.0f / rw, 1.0f / rh);
        set4(cfs.uv_rect, 0.0f, 0.0f, 1.0f, 1.0f);
        set4(cfs.post, std::clamp(frame.sharpness, 0.0f, 1.0f), std::max(frame.light.exposure, 0.0f), 1.0f, 0.0f);
        ctx.push_fragment_uniforms(0u, &cfs, static_cast<uint32_t>(sizeof(cfs)));
        ctx.bind_fragment_texture(0u, scene_color_.get(), linear_clamp_);
        ctx.draw(3u);
        ctx.end_pass();
    }

    stats_.passes = ctx.stats().passes;
    stats_.draws = ctx.stats().draws;
    stats_.instances = ctx.stats().instances;
    return true;
}

}  // namespace ants::app::render3d::gpu
