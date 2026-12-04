#include "ants_app/render3d/vfx_3d.hpp"
#include "shaders_3d_vfx.inc"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace ants::app::render3d {

namespace {

constexpr float kTwoPi = 6.28318530718f;

float lerpf(float a, float b, float u) noexcept {
    return a + (b - a) * u;
}

}  // namespace

VfxRenderer3D::~VfxRenderer3D() {
    shutdown();
}

bool VfxRenderer3D::init(std::string* error_out) {
    shutdown();
    if (!gl::loaded()) {
        if (error_out != nullptr) *error_out = "GL not loaded";
        return false;
    }

    if (!fire_prog_.compile("vfx_fire_instanced", kFireInstancedVs, kFireInstancedFs, error_out) ||
        !spark_prog_.compile("vfx_spark_instanced", kSparkInstancedVs, kSparkInstancedFs, error_out) ||
        !billboard_prog_.compile("vfx_billboard", kVfxBillboardVs, kVfxBillboardFs, error_out) ||
        !disc_prog_.compile("vfx_ground_disc", kVfxGroundVs, kVfxGroundFs, error_out)) {
        shutdown();
        return false;
    }

    fire_prog_.use();
    fire_prog_.set_int("u_fogTex", 0);
    spark_prog_.use();
    spark_prog_.set_int("u_fogTex", 0);
    billboard_prog_.use();
    billboard_prog_.set_int("u_fogTex", 0);
    disc_prog_.use();
    disc_prog_.set_int("u_fogTex", 0);
    gl::use_program(0u);

    if (!build_fire_mesh() || !build_spark_mesh() || !build_quad_meshes()) {
        if (error_out != nullptr) *error_out = "failed to create 3D VFX GPU buffers";
        shutdown();
        return false;
    }

    initialized_ = true;
    return true;
}

void VfxRenderer3D::shutdown() noexcept {
    initialized_ = false;
    if (gl::loaded()) {
        if (fire_inst_vbo_ != 0u) gl::delete_buffers(1, &fire_inst_vbo_);
        if (fire_ibo_ != 0u) gl::delete_buffers(1, &fire_ibo_);
        if (fire_vbo_ != 0u) gl::delete_buffers(1, &fire_vbo_);
        if (fire_vao_ != 0u) gl::delete_vertex_arrays(1, &fire_vao_);
        if (spark_inst_vbo_ != 0u) gl::delete_buffers(1, &spark_inst_vbo_);
        if (spark_ibo_ != 0u) gl::delete_buffers(1, &spark_ibo_);
        if (spark_vbo_ != 0u) gl::delete_buffers(1, &spark_vbo_);
        if (spark_vao_ != 0u) gl::delete_vertex_arrays(1, &spark_vao_);
        if (bb_inst_vbo_ != 0u) gl::delete_buffers(1, &bb_inst_vbo_);
        if (disc_inst_vbo_ != 0u) gl::delete_buffers(1, &disc_inst_vbo_);
        if (quad_vbo_ != 0u) gl::delete_buffers(1, &quad_vbo_);
        if (bb_vao_ != 0u) gl::delete_vertex_arrays(1, &bb_vao_);
        if (disc_vao_ != 0u) gl::delete_vertex_arrays(1, &disc_vao_);
    }
    fire_vao_ = fire_vbo_ = fire_ibo_ = fire_inst_vbo_ = 0u;
    spark_vao_ = spark_vbo_ = spark_ibo_ = spark_inst_vbo_ = 0u;
    bb_vao_ = disc_vao_ = quad_vbo_ = bb_inst_vbo_ = disc_inst_vbo_ = 0u;
    fire_inst_cap_ = spark_inst_cap_ = bb_inst_cap_ = disc_inst_cap_ = 0u;
    fire_prog_.destroy();
    spark_prog_.destroy();
    billboard_prog_.destroy();
    disc_prog_.destroy();
    vram_bytes_ = 0u;
}

bool VfxRenderer3D::build_fire_mesh() {
    struct FireVert {
        float cx, cy;
        float sx, sy, sz, sw;
        float mx, my, mz, mw;
    };
    uint32_t state = 0x1998F12Eu;
    auto rand01 = [&]() noexcept {
        state += 0x6D2B79F5u;
        uint32_t t = (state ^ (state >> 15)) * (1u | state);
        t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
        return static_cast<float>(t ^ (t >> 14)) / 4294967296.0f;
    };
    static constexpr float kCorners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    std::vector<FireVert> verts;
    std::vector<uint16_t> indices;
    uint16_t pcount = 0u;

    auto add_group = [&](int n, float kind, float spd_lo, float spd_hi, float sz_lo, float sz_hi,
                         float rise_lo, float rise_hi, float spread_pow) {
        for (int i = 0; i < n; ++i) {
            const float phase = (static_cast<float>(i) + rand01() * 0.85f) / static_cast<float>(n);
            const float rad = std::pow(rand01(), spread_pow);
            const float ang = rand01() * kTwoPi;
            const float bx = std::cos(ang) * rad;
            const float bz = std::sin(ang) * rad;
            const float rnd = rand01();
            const float spd = lerpf(spd_lo, spd_hi, rand01());
            const float sz = lerpf(sz_lo, sz_hi, rand01());
            const float rise = lerpf(rise_lo, rise_hi, rand01());
            const uint16_t base_v = static_cast<uint16_t>(pcount * 4u);
            for (int k = 0; k < 4; ++k) {
                verts.push_back(FireVert{kCorners[k][0], kCorners[k][1], phase, bx, bz, rnd, kind, spd, sz, rise});
            }
            indices.push_back(base_v); indices.push_back(static_cast<uint16_t>(base_v + 1u)); indices.push_back(static_cast<uint16_t>(base_v + 2u));
            indices.push_back(base_v); indices.push_back(static_cast<uint16_t>(base_v + 2u)); indices.push_back(static_cast<uint16_t>(base_v + 3u));
            ++pcount;
        }
    };

    // Contiguous alpha pass (smoke + main FBM flames + sparks) -> 1 instanced draw!
    fire_alpha_range_.first = 0u;
    add_group(24, 0.0f, 0.34f, 0.54f, 0.14f, 0.22f, 0.62f, 0.86f, 0.60f);
    add_group(84, 1.0f, 0.68f, 1.15f, 0.14f, 0.23f, 0.66f, 0.98f, 0.56f);
    add_group(44, 3.0f, 0.56f, 1.08f, 0.015f, 0.026f, 0.78f, 1.22f, 0.52f);
    fire_alpha_range_.count = static_cast<uint32_t>(indices.size());

    // Contiguous additive pass (incandescent white-gold core) -> 1 instanced draw!
    fire_add_range_.first = static_cast<uint32_t>(indices.size());
    add_group(28, 2.0f, 0.94f, 1.48f, 0.09f, 0.16f, 0.34f, 0.58f, 0.78f);
    fire_add_range_.count = static_cast<uint32_t>(indices.size()) - fire_add_range_.first;

    gl::gen_vertex_arrays(1, &fire_vao_);
    gl::gen_buffers(1, &fire_vbo_);
    gl::gen_buffers(1, &fire_ibo_);
    gl::gen_buffers(1, &fire_inst_vbo_);
    if (fire_vao_ == 0u || fire_vbo_ == 0u || fire_ibo_ == 0u || fire_inst_vbo_ == 0u) return false;

    gl::bind_vertex_array(fire_vao_);
    gl::bind_buffer(gl::kArrayBuffer, fire_vbo_);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(verts.size() * sizeof(FireVert)), verts.data(), gl::kStaticDraw);
    const gl::GLsizei vs = static_cast<gl::GLsizei>(sizeof(FireVert));
    gl::enable_vertex_attrib_array(0);
    gl::vertex_attrib_pointer(0, 2, gl::kFloat, gl::kFalse, vs, reinterpret_cast<const void*>(offsetof(FireVert, cx)));
    gl::enable_vertex_attrib_array(1);
    gl::vertex_attrib_pointer(1, 4, gl::kFloat, gl::kFalse, vs, reinterpret_cast<const void*>(offsetof(FireVert, sx)));
    gl::enable_vertex_attrib_array(2);
    gl::vertex_attrib_pointer(2, 4, gl::kFloat, gl::kFalse, vs, reinterpret_cast<const void*>(offsetof(FireVert, mx)));

    fire_inst_cap_ = 64u * sizeof(FireEmitter3D);
    gl::bind_buffer(gl::kArrayBuffer, fire_inst_vbo_);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(fire_inst_cap_), nullptr, gl::kDynamicDraw);
    const gl::GLsizei is = static_cast<gl::GLsizei>(sizeof(FireEmitter3D));
    gl::enable_vertex_attrib_array(3);
    gl::vertex_attrib_pointer(3, 4, gl::kFloat, gl::kFalse, is, reinterpret_cast<const void*>(0));
    gl::vertex_attrib_divisor(3, 1);
    gl::enable_vertex_attrib_array(4);
    gl::vertex_attrib_pointer(4, 4, gl::kFloat, gl::kFalse, is, reinterpret_cast<const void*>(16));
    gl::vertex_attrib_divisor(4, 1);

    gl::bind_buffer(gl::kElementArrayBuffer, fire_ibo_);
    gl::buffer_data(gl::kElementArrayBuffer, static_cast<gl::GLsizeiptr>(indices.size() * sizeof(uint16_t)), indices.data(), gl::kStaticDraw);
    gl::bind_vertex_array(0u);

    vram_bytes_ += verts.size() * sizeof(FireVert) + indices.size() * sizeof(uint16_t) + fire_inst_cap_;
    return true;
}

bool VfxRenderer3D::build_spark_mesh() {
    struct SparkVert {
        float cx, cy;
        float dx, dy, dz, ph;
        float mx, my, mz, mw;
    };
    uint32_t state = 0x1998B0ABu;
    auto rand01 = [&]() noexcept {
        state += 0x6D2B79F5u;
        uint32_t t = (state ^ (state >> 15)) * (1u | state);
        t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
        return static_cast<float>(t ^ (t >> 14)) / 4294967296.0f;
    };
    static constexpr float kCorners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    std::vector<SparkVert> verts;
    std::vector<uint16_t> indices;
    uint16_t pcount = 0u;

    auto add_group = [&](int n, float kind, float spd_lo, float spd_hi, float sz_lo, float sz_hi, float up_bias) {
        for (int i = 0; i < n; ++i) {
            const float phase = (static_cast<float>(i) + rand01() * 0.85f) / static_cast<float>(n);
            const float theta = rand01() * kTwoPi;
            const float z = (rand01() * 2.0f - 1.0f) * (1.0f - up_bias * 0.45f) + up_bias;
            const float xy = std::sqrt(std::max(0.01f, 1.0f - std::min(0.98f, z * z)));
            const float dx = std::cos(theta) * xy;
            const float dy = z;
            const float dz = std::sin(theta) * xy;
            const float inv = 1.0f / std::max(1e-4f, std::sqrt(dx * dx + dy * dy + dz * dz));
            const float spd = lerpf(spd_lo, spd_hi, rand01());
            const float sz = lerpf(sz_lo, sz_hi, rand01());
            const float rnd = rand01();
            const uint16_t base_v = static_cast<uint16_t>(pcount * 4u);
            for (int k = 0; k < 4; ++k) {
                verts.push_back(SparkVert{kCorners[k][0], kCorners[k][1], dx * inv, dy * inv, dz * inv, phase, kind, spd, sz, rnd});
            }
            indices.push_back(base_v); indices.push_back(static_cast<uint16_t>(base_v + 1u)); indices.push_back(static_cast<uint16_t>(base_v + 2u));
            indices.push_back(base_v); indices.push_back(static_cast<uint16_t>(base_v + 2u)); indices.push_back(static_cast<uint16_t>(base_v + 3u));
            ++pcount;
        }
    };

    // Alpha pass (smoke + ballistic streaks + crackle pops) -> 1 instanced draw!
    spark_alpha_range_.first = 0u;
    add_group(12, 0.0f, 0.52f, 0.86f, 0.58f, 0.98f, 0.65f);
    add_group(28, 2.0f, 1.25f, 2.35f, 0.24f, 0.44f, 0.35f);
    add_group(8,  3.0f, 1.50f, 2.60f, 0.28f, 0.50f, 0.30f);
    spark_alpha_range_.count = static_cast<uint32_t>(indices.size());

    // Additive pass (molten ember fuse core) -> 1 instanced draw!
    spark_add_range_.first = static_cast<uint32_t>(indices.size());
    add_group(6, 1.0f, 1.30f, 2.00f, 0.44f, 0.76f, 0.15f);
    spark_add_range_.count = static_cast<uint32_t>(indices.size()) - spark_add_range_.first;

    gl::gen_vertex_arrays(1, &spark_vao_);
    gl::gen_buffers(1, &spark_vbo_);
    gl::gen_buffers(1, &spark_ibo_);
    gl::gen_buffers(1, &spark_inst_vbo_);
    if (spark_vao_ == 0u || spark_vbo_ == 0u || spark_ibo_ == 0u || spark_inst_vbo_ == 0u) return false;

    gl::bind_vertex_array(spark_vao_);
    gl::bind_buffer(gl::kArrayBuffer, spark_vbo_);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(verts.size() * sizeof(SparkVert)), verts.data(), gl::kStaticDraw);
    const gl::GLsizei vs = static_cast<gl::GLsizei>(sizeof(SparkVert));
    gl::enable_vertex_attrib_array(0);
    gl::vertex_attrib_pointer(0, 2, gl::kFloat, gl::kFalse, vs, reinterpret_cast<const void*>(offsetof(SparkVert, cx)));
    gl::enable_vertex_attrib_array(1);
    gl::vertex_attrib_pointer(1, 4, gl::kFloat, gl::kFalse, vs, reinterpret_cast<const void*>(offsetof(SparkVert, dx)));
    gl::enable_vertex_attrib_array(2);
    gl::vertex_attrib_pointer(2, 4, gl::kFloat, gl::kFalse, vs, reinterpret_cast<const void*>(offsetof(SparkVert, mx)));

    spark_inst_cap_ = 64u * sizeof(SparkEmitter3D);
    gl::bind_buffer(gl::kArrayBuffer, spark_inst_vbo_);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(spark_inst_cap_), nullptr, gl::kDynamicDraw);
    const gl::GLsizei is = static_cast<gl::GLsizei>(sizeof(SparkEmitter3D));
    gl::enable_vertex_attrib_array(3);
    gl::vertex_attrib_pointer(3, 4, gl::kFloat, gl::kFalse, is, reinterpret_cast<const void*>(0));
    gl::vertex_attrib_divisor(3, 1);
    gl::enable_vertex_attrib_array(4);
    gl::vertex_attrib_pointer(4, 4, gl::kFloat, gl::kFalse, is, reinterpret_cast<const void*>(16));
    gl::vertex_attrib_divisor(4, 1);

    gl::bind_buffer(gl::kElementArrayBuffer, spark_ibo_);
    gl::buffer_data(gl::kElementArrayBuffer, static_cast<gl::GLsizeiptr>(indices.size() * sizeof(uint16_t)), indices.data(), gl::kStaticDraw);
    gl::bind_vertex_array(0u);

    vram_bytes_ += verts.size() * sizeof(SparkVert) + indices.size() * sizeof(uint16_t) + spark_inst_cap_;
    return true;
}

bool VfxRenderer3D::build_quad_meshes() {
    static constexpr float kQuadVerts[12] = {
        -1.0f, -1.0f,  1.0f, -1.0f,  1.0f,  1.0f,
        -1.0f, -1.0f,  1.0f,  1.0f, -1.0f,  1.0f
    };
    gl::gen_buffers(1, &quad_vbo_);
    gl::gen_vertex_arrays(1, &bb_vao_);
    gl::gen_buffers(1, &bb_inst_vbo_);
    gl::gen_vertex_arrays(1, &disc_vao_);
    gl::gen_buffers(1, &disc_inst_vbo_);
    if (quad_vbo_ == 0u || bb_vao_ == 0u || bb_inst_vbo_ == 0u || disc_vao_ == 0u || disc_inst_vbo_ == 0u) return false;

    gl::bind_buffer(gl::kArrayBuffer, quad_vbo_);
    gl::buffer_data(gl::kArrayBuffer, sizeof(kQuadVerts), kQuadVerts, gl::kStaticDraw);

    auto setup_inst_vao = [&](gl::GLuint vao, gl::GLuint inst_vbo, size_t& cap, size_t stride) {
        cap = 256u * stride;
        gl::bind_vertex_array(vao);
        gl::bind_buffer(gl::kArrayBuffer, quad_vbo_);
        gl::enable_vertex_attrib_array(0);
        gl::vertex_attrib_pointer(0, 2, gl::kFloat, gl::kFalse, 0, nullptr);

        gl::bind_buffer(gl::kArrayBuffer, inst_vbo);
        gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(cap), nullptr, gl::kDynamicDraw);
        const gl::GLsizei s = static_cast<gl::GLsizei>(stride);
        for (gl::GLuint loc = 1u; loc <= 4u; ++loc) {
            gl::enable_vertex_attrib_array(loc);
            gl::vertex_attrib_pointer(loc, 4, gl::kFloat, gl::kFalse, s, reinterpret_cast<const void*>((loc - 1u) * 16u));
            gl::vertex_attrib_divisor(loc, 1);
        }
        gl::bind_vertex_array(0u);
    };
    setup_inst_vao(bb_vao_, bb_inst_vbo_, bb_inst_cap_, sizeof(VfxBillboard3D));
    setup_inst_vao(disc_vao_, disc_inst_vbo_, disc_inst_cap_, sizeof(VfxGroundDisc3D));
    gl::bind_buffer(gl::kArrayBuffer, 0u);

    vram_bytes_ += sizeof(kQuadVerts) + bb_inst_cap_ + disc_inst_cap_;
    return true;
}

void VfxRenderer3D::ensure_vbo_capacity(gl::GLuint vbo, size_t& cap_bytes, size_t need_bytes) {
    if (need_bytes <= cap_bytes) return;
    const size_t new_cap = std::max(need_bytes, cap_bytes * 2u);
    vram_bytes_ += (new_cap - cap_bytes);
    cap_bytes = new_cap;
    gl::bind_buffer(gl::kArrayBuffer, vbo);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(cap_bytes), nullptr, gl::kDynamicDraw);
}

uint32_t VfxRenderer3D::draw(const VfxFrameData& data,
                             const float view_proj[16],
                             const float cam_right[3],
                             const float cam_up[3],
                             gl::GLuint fog_tex,
                             float map_w, float map_h,
                             bool fog_enabled,
                             uint32_t* fire_spark_draws_out) {
    if (!initialized_) return 0u;
    uint32_t draws = 0u;
    uint32_t fs_draws = 0u;

    const bool any_vfx = !data.fire_emitters.empty() || !data.spark_emitters.empty() ||
                         !data.alpha_discs.empty() || !data.additive_discs.empty() ||
                         !data.alpha_billboards.empty() || !data.additive_billboards.empty();
    if (!any_vfx) {
        if (fire_spark_draws_out != nullptr) *fire_spark_draws_out = 0u;
        return 0u;
    }

    gl::disable(gl::kCullFace);
    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kFalse);
    gl::depth_func(gl::kLequal);
    gl::enable(gl::kBlend);
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, fog_tex);

    // 1. Ground-plane discs (scorch craters, shockwaves, xmarks, power-up glow rings, water splash rings)
    if (!data.alpha_discs.empty() || !data.additive_discs.empty()) {
        disc_prog_.use();
        disc_prog_.set_mat4("u_viewProj", view_proj);
        disc_prog_.set_vec2("u_mapSize", map_w, map_h);
        disc_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(disc_vao_);

        if (!data.alpha_discs.empty()) {
            const size_t bytes = data.alpha_discs.size() * sizeof(VfxGroundDisc3D);
            ensure_vbo_capacity(disc_inst_vbo_, disc_inst_cap_, bytes);
            gl::bind_buffer(gl::kArrayBuffer, disc_inst_vbo_);
            gl::buffer_sub_data(gl::kArrayBuffer, 0, static_cast<gl::GLsizeiptr>(bytes), data.alpha_discs.data());
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.alpha_discs.size()));
            ++draws;
        }
        if (!data.additive_discs.empty()) {
            const size_t bytes = data.additive_discs.size() * sizeof(VfxGroundDisc3D);
            ensure_vbo_capacity(disc_inst_vbo_, disc_inst_cap_, bytes);
            gl::bind_buffer(gl::kArrayBuffer, disc_inst_vbo_);
            gl::buffer_sub_data(gl::kArrayBuffer, 0, static_cast<gl::GLsizeiptr>(bytes), data.additive_discs.data());
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.additive_discs.size()));
            ++draws;
        }
    }

    // 2. Instanced Volumetric Fire Walls (<= 2 draws total for any number of fire walls!)
    if (!data.fire_emitters.empty()) {
        const size_t bytes = data.fire_emitters.size() * sizeof(FireEmitter3D);
        ensure_vbo_capacity(fire_inst_vbo_, fire_inst_cap_, bytes);
        gl::bind_buffer(gl::kArrayBuffer, fire_inst_vbo_);
        gl::buffer_sub_data(gl::kArrayBuffer, 0, static_cast<gl::GLsizeiptr>(bytes), data.fire_emitters.data());

        fire_prog_.use();
        fire_prog_.set_mat4("u_viewProj", view_proj);
        fire_prog_.set_vec3("u_camRight", cam_right);
        fire_prog_.set_vec3("u_camUp", cam_up);
        fire_prog_.set_vec2("u_mapSize", map_w, map_h);
        fire_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(fire_vao_);

        const gl::GLsizei n_inst = static_cast<gl::GLsizei>(data.fire_emitters.size());
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(fire_alpha_range_.count),
                                    gl::kUnsignedShort,
                                    reinterpret_cast<const void*>(static_cast<size_t>(fire_alpha_range_.first) * sizeof(uint16_t)),
                                    n_inst);
        ++draws; ++fs_draws;

        gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(fire_add_range_.count),
                                    gl::kUnsignedShort,
                                    reinterpret_cast<const void*>(static_cast<size_t>(fire_add_range_.first) * sizeof(uint16_t)),
                                    n_inst);
        ++draws; ++fs_draws;
    }

    // 3. Instanced Volumetric Bomb Fuse Sparks (<= 2 draws total even on Bombz Away!)
    if (!data.spark_emitters.empty()) {
        const size_t bytes = data.spark_emitters.size() * sizeof(SparkEmitter3D);
        ensure_vbo_capacity(spark_inst_vbo_, spark_inst_cap_, bytes);
        gl::bind_buffer(gl::kArrayBuffer, spark_inst_vbo_);
        gl::buffer_sub_data(gl::kArrayBuffer, 0, static_cast<gl::GLsizeiptr>(bytes), data.spark_emitters.data());

        spark_prog_.use();
        spark_prog_.set_mat4("u_viewProj", view_proj);
        spark_prog_.set_vec3("u_camRight", cam_right);
        spark_prog_.set_vec3("u_camUp", cam_up);
        spark_prog_.set_vec2("u_mapSize", map_w, map_h);
        spark_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(spark_vao_);

        const gl::GLsizei n_inst = static_cast<gl::GLsizei>(data.spark_emitters.size());
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(spark_alpha_range_.count),
                                    gl::kUnsignedShort,
                                    reinterpret_cast<const void*>(static_cast<size_t>(spark_alpha_range_.first) * sizeof(uint16_t)),
                                    n_inst);
        ++draws; ++fs_draws;

        gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(spark_add_range_.count),
                                    gl::kUnsignedShort,
                                    reinterpret_cast<const void*>(static_cast<size_t>(spark_add_range_.first) * sizeof(uint16_t)),
                                    n_inst);
        ++draws; ++fs_draws;
    }

    // 4. Instanced 3D Volumetric Billboards (explosions, smoke, battles, steam, splashes, burns, deaths, getpow, bump)
    if (!data.alpha_billboards.empty() || !data.additive_billboards.empty()) {
        billboard_prog_.use();
        billboard_prog_.set_mat4("u_viewProj", view_proj);
        billboard_prog_.set_vec3("u_camRight", cam_right);
        billboard_prog_.set_vec3("u_camUp", cam_up);
        billboard_prog_.set_vec2("u_mapSize", map_w, map_h);
        billboard_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(bb_vao_);

        if (!data.alpha_billboards.empty()) {
            const size_t bytes = data.alpha_billboards.size() * sizeof(VfxBillboard3D);
            ensure_vbo_capacity(bb_inst_vbo_, bb_inst_cap_, bytes);
            gl::bind_buffer(gl::kArrayBuffer, bb_inst_vbo_);
            gl::buffer_sub_data(gl::kArrayBuffer, 0, static_cast<gl::GLsizeiptr>(bytes), data.alpha_billboards.data());
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.alpha_billboards.size()));
            ++draws;
        }
        if (!data.additive_billboards.empty()) {
            const size_t bytes = data.additive_billboards.size() * sizeof(VfxBillboard3D);
            ensure_vbo_capacity(bb_inst_vbo_, bb_inst_cap_, bytes);
            gl::bind_buffer(gl::kArrayBuffer, bb_inst_vbo_);
            gl::buffer_sub_data(gl::kArrayBuffer, 0, static_cast<gl::GLsizeiptr>(bytes), data.additive_billboards.data());
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.additive_billboards.size()));
            ++draws;
        }
    }

    gl::bind_vertex_array(0u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    if (fire_spark_draws_out != nullptr) *fire_spark_draws_out = fs_draws;
    return draws;
}

}  // namespace ants::app::render3d
