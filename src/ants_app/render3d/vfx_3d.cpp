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

constexpr const char* kVfxLightningVs = R"GLSL(
layout(location = 0) in vec2 a_corner;
layout(location = 1) in vec4 i_p0w0;   // xyz=p0, w=w0
layout(location = 2) in vec4 i_p1w1;   // xyz=p1, w=w1
layout(location = 3) in vec4 i_color;  // rgba
layout(location = 4) in vec4 i_meta;   // x=coreSharp, y=strikeX, z=strikeZ, w=fogExempt

uniform mat4 u_viewProj;
uniform vec3 u_camRight;
uniform vec3 u_camUp;

out vec2 v_localPos;
out vec2 v_segMeta;
out vec4 v_color;
out vec4 v_meta;

void main() {
    vec3 p0 = i_p0w0.xyz;
    vec3 p1 = i_p1w1.xyz;
    float w0 = max(i_p0w0.w, 0.005);
    float w1 = max(i_p1w1.w, 0.005);
    vec3 d = p1 - p0;
    vec2 d2 = vec2(dot(d, u_camRight), dot(d, u_camUp));
    float len2 = length(d2);
    vec2 dir2 = (len2 > 1e-4) ? (d2 / len2) : vec2(0.0, -1.0);
    vec2 perp2 = vec2(-dir2.y, dir2.x);

    float t = a_corner.y * 0.5 + 0.5;
    float w = mix(w0, w1, t);
    float endCap = max(w0, w1);
    vec3 axisCam = u_camRight * dir2.x + u_camUp * dir2.y;
    vec3 sideCam = u_camRight * perp2.x + u_camUp * perp2.y;

    vec3 wPos = mix(p0, p1, t) + axisCam * (a_corner.y * endCap) + sideCam * (a_corner.x * w);
    gl_Position = u_viewProj * vec4(wPos, 1.0);

    v_localPos = vec2(a_corner.x * w, a_corner.y * (0.5 * len2 + endCap));
    v_segMeta = vec2(0.5 * len2, w);
    v_color = i_color;
    v_meta = i_meta;
}
)GLSL";

constexpr const char* kVfxLightningFs = R"GLSL(
in vec2 v_localPos;
in vec2 v_segMeta;
in vec4 v_color;
in vec4 v_meta;

uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
out vec4 fragColor;

void main() {
    float fogVis = 1.0;
    if (u_fogEnabled != 0 && v_meta.w < 0.5) {
        fogVis = smoothstep(0.58, 0.88, texture(u_fogTex, clamp(v_meta.yz / u_mapSize, vec2(0.001), vec2(0.999))).r);
        if (fogVis < 0.01) discard;
    }

    float halfLen = v_segMeta.x;
    float w = max(v_segMeta.y, 1e-4);
    float cy = clamp(v_localPos.y, -halfLen, halfLen);
    float d = length(vec2(v_localPos.x, v_localPos.y - cy)) / w;
    if (d >= 1.0) discard;

    float capOver = max(0.0, abs(v_localPos.y) - halfLen) / w;
    float capWeld = mix(1.0, 0.58, smoothstep(0.0, 0.85, capOver));

    float sharp = max(v_meta.x, 1.5);
    float edge = 1.0 - smoothstep(0.62, 1.0, d);
    float beam = exp(-d * d * sharp) * edge;
    float hotCore = exp(-d * d * (sharp * 2.4));
    float a = clamp(beam * capWeld * v_color.a, 0.0, 1.0) * fogVis;
    if (a < 0.008) discard;
    vec3 col = mix(v_color.rgb, vec3(1.0, 1.0, 1.0), clamp(hotCore * 0.88, 0.0, 1.0));
    fragColor = vec4(col, a);
}
)GLSL";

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
        !disc_prog_.compile("vfx_ground_disc", kVfxGroundVs, kVfxGroundFs, error_out) ||
        !lightning_prog_.compile("vfx_lightning_beam", kVfxLightningVs, kVfxLightningFs, error_out)) {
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
    lightning_prog_.use();
    lightning_prog_.set_int("u_fogTex", 0);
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
        if (lightning_inst_vbo_ != 0u) gl::delete_buffers(1, &lightning_inst_vbo_);
        if (quad_vbo_ != 0u) gl::delete_buffers(1, &quad_vbo_);
        if (bb_vao_ != 0u) gl::delete_vertex_arrays(1, &bb_vao_);
        if (disc_vao_ != 0u) gl::delete_vertex_arrays(1, &disc_vao_);
        if (lightning_vao_ != 0u) gl::delete_vertex_arrays(1, &lightning_vao_);
    }
    fire_vao_ = fire_vbo_ = fire_ibo_ = fire_inst_vbo_ = 0u;
    spark_vao_ = spark_vbo_ = spark_ibo_ = spark_inst_vbo_ = 0u;
    bb_vao_ = disc_vao_ = lightning_vao_ = quad_vbo_ = bb_inst_vbo_ = disc_inst_vbo_ = lightning_inst_vbo_ = 0u;
    fire_inst_cap_ = spark_inst_cap_ = bb_inst_cap_ = disc_inst_cap_ = lightning_inst_cap_ = 0u;
    fire_prog_.destroy();
    spark_prog_.destroy();
    billboard_prog_.destroy();
    disc_prog_.destroy();
    lightning_prog_.destroy();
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
    gl::gen_vertex_arrays(1, &lightning_vao_);
    gl::gen_buffers(1, &lightning_inst_vbo_);
    if (quad_vbo_ == 0u || bb_vao_ == 0u || bb_inst_vbo_ == 0u ||
        disc_vao_ == 0u || disc_inst_vbo_ == 0u ||
        lightning_vao_ == 0u || lightning_inst_vbo_ == 0u) return false;

    gl::bind_buffer(gl::kArrayBuffer, quad_vbo_);
    gl::buffer_data(gl::kArrayBuffer, sizeof(kQuadVerts), kQuadVerts, gl::kStaticDraw);

    auto setup_inst_vao = [&](gl::GLuint vao, gl::GLuint inst_vbo, size_t& cap, size_t stride, size_t init_count) {
        cap = init_count * stride;
        gl::bind_vertex_array(vao);
        gl::bind_buffer(gl::kArrayBuffer, quad_vbo_);
        gl::enable_vertex_attrib_array(0);
        gl::vertex_attrib_pointer(0, 2, gl::kFloat, gl::kFalse, 0, nullptr);

        gl::bind_buffer(gl::kArrayBuffer, inst_vbo);
        gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(cap), nullptr, gl::kDynamicDraw);
        const gl::GLsizei s = static_cast<gl::GLsizei>(stride);
        for (gl::GLuint loc = 1u; loc <= 4u; ++loc) {
            gl::enable_vertex_attrib_array(loc);
            gl::vertex_attrib_pointer(loc, 4, gl::kFloat, gl::kFalse, s, reinterpret_cast<const void*>(static_cast<uintptr_t>((loc - 1u) * 16u)));
            gl::vertex_attrib_divisor(loc, 1);
        }
        gl::bind_vertex_array(0u);
    };
    setup_inst_vao(bb_vao_, bb_inst_vbo_, bb_inst_cap_, sizeof(VfxBillboard3D), 256u);
    setup_inst_vao(disc_vao_, disc_inst_vbo_, disc_inst_cap_, sizeof(VfxGroundDisc3D), 256u);
    setup_inst_vao(lightning_vao_, lightning_inst_vbo_, lightning_inst_cap_, sizeof(VfxLightningBeam3D), 96u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);

    vram_bytes_ += sizeof(kQuadVerts) + bb_inst_cap_ + disc_inst_cap_ + lightning_inst_cap_;
    return true;
}

void VfxRenderer3D::stream_vbo(gl::GLuint vbo, size_t& peak_bytes, const void* ptr, size_t bytes) {
    if (bytes > peak_bytes) {
        vram_bytes_ += (bytes - peak_bytes);
        peak_bytes = bytes;
    }
    gl::bind_buffer(gl::kArrayBuffer, vbo);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(bytes), ptr, gl::kStreamDraw);
}

uint32_t VfxRenderer3D::draw(const VfxFrameData& data,
                             const float view_proj[16],
                             const float cam_right[3],
                             const float cam_up[3],
                             gl::GLuint fog_tex,
                             float map_w, float map_h,
                             bool fog_enabled,
                             uint32_t* fire_spark_draws_out,
                             bool hyperrealism) {
    if (!initialized_) return 0u;
    uint32_t draws = 0u;
    uint32_t fs_draws = 0u;

    const bool any_vfx = !data.fire_emitters.empty() || !data.spark_emitters.empty() ||
                         !data.alpha_discs.empty() || !data.additive_discs.empty() ||
                         !data.alpha_billboards.empty() || !data.additive_billboards.empty() ||
                         !data.lightning_beams.empty() ||
                         !data.overlay_discs.empty();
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

    // 1. Ground-plane discs (scorch craters, shockwaves, power-up glow rings, water splash rings)
    if (!data.alpha_discs.empty() || !data.additive_discs.empty()) {
        disc_prog_.use();
        disc_prog_.set_int("u_hyperrealism", hyperrealism ? 1 : 0);
        disc_prog_.set_mat4("u_viewProj", view_proj);
        disc_prog_.set_vec2("u_mapSize", map_w, map_h);
        disc_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(disc_vao_);

        if (!data.alpha_discs.empty()) {
            stream_vbo(disc_inst_vbo_, disc_inst_cap_, data.alpha_discs.data(), data.alpha_discs.size() * sizeof(VfxGroundDisc3D));
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.alpha_discs.size()));
            ++draws;
        }
        if (!data.additive_discs.empty()) {
            stream_vbo(disc_inst_vbo_, disc_inst_cap_, data.additive_discs.data(), data.additive_discs.size() * sizeof(VfxGroundDisc3D));
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.additive_discs.size()));
            ++draws;
        }
    }

    // 2. Instanced Volumetric Fire Walls (<= 2 draws total for any number of fire walls!)
    if (!data.fire_emitters.empty()) {
        stream_vbo(fire_inst_vbo_, fire_inst_cap_, data.fire_emitters.data(), data.fire_emitters.size() * sizeof(FireEmitter3D));

        fire_prog_.use();
        fire_prog_.set_int("u_hyperrealism", hyperrealism ? 1 : 0);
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
        stream_vbo(spark_inst_vbo_, spark_inst_cap_, data.spark_emitters.data(), data.spark_emitters.size() * sizeof(SparkEmitter3D));

        spark_prog_.use();
        spark_prog_.set_int("u_hyperrealism", hyperrealism ? 1 : 0);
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
        billboard_prog_.set_int("u_hyperrealism", hyperrealism ? 1 : 0);
        billboard_prog_.set_mat4("u_viewProj", view_proj);
        billboard_prog_.set_vec3("u_camRight", cam_right);
        billboard_prog_.set_vec3("u_camUp", cam_up);
        billboard_prog_.set_vec2("u_mapSize", map_w, map_h);
        billboard_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(bb_vao_);

        if (!data.alpha_billboards.empty()) {
            stream_vbo(bb_inst_vbo_, bb_inst_cap_, data.alpha_billboards.data(), data.alpha_billboards.size() * sizeof(VfxBillboard3D));
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.alpha_billboards.size()));
            ++draws;
        }
        if (!data.additive_billboards.empty()) {
            stream_vbo(bb_inst_vbo_, bb_inst_cap_, data.additive_billboards.data(), data.additive_billboards.size() * sizeof(VfxBillboard3D));
            gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kOne, gl::kOneMinusSrcAlpha);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.additive_billboards.size()));
            ++draws;
        }
    }

    // 4b. Instanced 3D Storm Cloud-to-Ground Lightning Bolts (additive capsule beams; 0 draws unless bolt active)
    if (!data.lightning_beams.empty()) {
        lightning_prog_.use();
        lightning_prog_.set_mat4("u_viewProj", view_proj);
        lightning_prog_.set_vec3("u_camRight", cam_right);
        lightning_prog_.set_vec3("u_camUp", cam_up);
        lightning_prog_.set_vec2("u_mapSize", map_w, map_h);
        lightning_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(lightning_vao_);
        stream_vbo(lightning_inst_vbo_, lightning_inst_cap_, data.lightning_beams.data(),
                   data.lightning_beams.size() * sizeof(VfxLightningBeam3D));
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOne, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.lightning_beams.size()));
        ++draws;
    }

    // 5. Topmost depth-disabled overlay discs (e.g. xmarks click indicator, always unoccluded above items/ants/VFX)
    if (!data.overlay_discs.empty()) {
        gl::disable(gl::kDepthTest);
        disc_prog_.use();
        disc_prog_.set_int("u_hyperrealism", hyperrealism ? 1 : 0);
        disc_prog_.set_mat4("u_viewProj", view_proj);
        disc_prog_.set_vec2("u_mapSize", map_w, map_h);
        disc_prog_.set_int("u_fogEnabled", 0);
        gl::bind_vertex_array(disc_vao_);
        stream_vbo(disc_inst_vbo_, disc_inst_cap_, data.overlay_discs.data(), data.overlay_discs.size() * sizeof(VfxGroundDisc3D));
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(data.overlay_discs.size()));
        ++draws;
        gl::enable(gl::kDepthTest);
    }

    gl::bind_vertex_array(0u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    if (fire_spark_draws_out != nullptr) *fire_spark_draws_out = fs_draws;
    return draws;
}

const char* VfxRenderer3D::billboard_fs_source() noexcept { return kVfxBillboardFs; }
const char* VfxRenderer3D::disc_fs_source() noexcept { return kVfxGroundFs; }
const char* VfxRenderer3D::lightning_fs_source() noexcept { return kVfxLightningFs; }

}  // namespace ants::app::render3d
