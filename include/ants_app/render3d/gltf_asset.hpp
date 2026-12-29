#pragma once

// glTF 2.0 (.glb) rigid-node mesh merger, RGBA32F pose texture baker, and shared GL texture cache.
// Separates pure-CPU parsing & animation baking (testable without a GPU under SDL_VIDEODRIVER=dummy)
// from OpenGL 3.3 Core / WebGL2 GPU upload via ants::gl::*.

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/model_pack.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ants::app::render3d {

inline constexpr uint32_t kMaxMaterialsPerAsset = 64u;
inline constexpr uint32_t kMaxNodesPerAsset = 255u;

inline constexpr uint8_t kRigidFlagHasUv         = 1u << 0;  // 1u
inline constexpr uint8_t kRigidFlagEyelid        = 1u << 1;  // 2u
inline constexpr uint8_t kRigidFlagWeatherWinter = 1u << 2;  // 4u
inline constexpr uint8_t kRigidFlagWeatherRain   = 1u << 3;  // 8u
inline constexpr uint8_t kRigidFlagClosedLid     = 1u << 4;  // 16u (replacement mesh for a closed eye)
inline constexpr uint8_t kRigidFlagInedible = 1u << 6;
inline constexpr uint8_t kRigidFlagSkinned       = 1u << 5;  // 32u (glTF linear blend skinning via a_joints/a_weights)

/// 52-byte tightly packed merged rigid + skinned vertex.
struct RigidVertex {
    float px{0.0f}, py{0.0f}, pz{0.0f};      // location 0: vec3 a_pos
    float nx{0.0f}, ny{1.0f}, nz{0.0f};      // location 1: vec3 a_normal
    float u{0.0f}, v{0.0f};                  // location 2: vec2 a_uv
    uint8_t cr{255}, cg{255}, cb{255}, ca{255};  // location 3: normalized ubyte4 a_color
    uint8_t node_idx{0};                     // location 4.x: rigid node index
    uint8_t team_slot{0};                    // location 4.y: 0=fixed, 1=chitin_team, 2=chitin_dark
    uint8_t mat_idx{0};                      // location 4.z: index into MaterialBlock[64]
    uint8_t flags{0};                        // location 4.w: bit 0=has_uv, 1=eyelid, 2=winter, 3=rain, 5=skinned, 6=inedible
    uint16_t j0{0}, j1{0}, j2{0}, j3{0};     // location 8: uvec4 a_joints (pose texture slot indices)
    uint8_t w0{255}, w1{0}, w2{0}, w3{0};    // location 9: normalized vec4 a_weights
};
static_assert(sizeof(RigidVertex) == 52, "RigidVertex must be 52 bytes");

/// 48-byte aligned per-instance GPU attribute payload (3 x vec4 at locations 5, 6, 7).
struct alignas(16) InstanceData3D {
    float x{0.0f}, y{0.0f}, z{0.0f}, yaw{0.0f};                    // loc 5: i_posYaw
    float pose_row{0.0f}, clip_max_row{0.0f}, scale{1.0f}, extra{0.0f};  // loc 6: i_animScale
    float team_id{0.0f}, allow_underwater{0.0f}, flags{0.0f}, phase{0.0f};  // loc 7: i_teamMeta, phase <= -100 encodes a bite slot
};
static_assert(sizeof(InstanceData3D) == 48, "InstanceData3D must be 48 bytes");

// Cache the transform actually uploaded to the caster shader. Rounding positions,
// angles or fractional animation rows can hold a moving silhouette for several frames.
inline uint64_t mix_shadow_transform(uint64_t hash, const InstanceData3D& inst, bool settled_idle = false) noexcept {
    const auto mix = [&hash](float value) {
        uint32_t bits{};
        static_assert(sizeof(bits) == sizeof(value));
        std::memcpy(&bits, &value, sizeof(bits));
        hash = (hash ^ bits) * UINT64_C(1099511628211);
    };
    mix(inst.x);
    mix(inst.y);
    mix(inst.z);
    mix(inst.yaw);
    mix(inst.scale);
    if (!settled_idle) {
        mix(inst.pose_row);
        mix(inst.clip_max_row);
    }
    mix(inst.allow_underwater);
    // Only carried items use pitch and roll. Ant blink phase is color-pass only.
    if (inst.flags < -0.5f || inst.flags > 1.5f) {
        mix(inst.extra);
        mix(inst.phase);
    }
    return hash;
}

/// std140 MaterialBlock UBO payload uploaded per asset (binding point 2).
struct alignas(16) MaterialBlockUbo {
    float base_color[kMaxMaterialsPerAsset][4]{};  // linear RGB + alpha
    float pbr[kMaxMaterialsPerAsset][4]{};         // metallic, roughness, normalScale, matKind
    float emissive[kMaxMaterialsPerAsset][4]{};    // linear emissive RGB + hasNormalTex (0/1)
    float tex_layers[kMaxMaterialsPerAsset][4]{};  // x=baseLayer, y=normalLayer, z=mrLayer, w=unused
};
static_assert(sizeof(MaterialBlockUbo) == kMaxMaterialsPerAsset * 64u, "MaterialBlockUbo std140 size");

struct BakedMatTexRef {
    std::string base_uri;
    std::string normal_uri;
    std::string mr_uri;
    int32_t emb_base{-1};
    int32_t emb_normal{-1};
    int32_t emb_mr{-1};
};

struct BakedBatch {
    uint32_t first_index{0};
    uint32_t index_count{0};
    bool is_blend{false};
    bool double_sided{false};
};

/// Local-space open/closed pose of one translation/scale-driven eyelid node, captured from the model's "Blink" clip.
/// Row-major 3x4 affine local matrices; the vertex shader blends them by the per-instance blink weight and composes
/// the result with the parent node's current animated pose so the lid stays attached during any body clip.
struct EyelidBlink {
    int32_t node{-1};
    int32_t parent{-1};
    float open[12]{};
    float closed[12]{};
};
inline constexpr size_t kMaxEyelidBlinks = 16;

struct BakedClip {
    std::string name;
    std::string key_lower;
    uint32_t start_row{0};
    uint32_t frame_count{1};
    float duration{0.0f};
    float sample_fps{30.0f};
};

/// Pure-CPU parsed and pose-baked glTF 2.0 rigid-node asset.
struct BakedGltfCpu {
    std::vector<RigidVertex> vertices;
    std::vector<uint32_t> indices;
    MaterialBlockUbo material_ubo{};
    std::array<BakedMatTexRef, kMaxMaterialsPerAsset> material_tex_refs{};
    std::array<bool, kMaxMaterialsPerAsset> canopy_material{};
    uint32_t material_count{0};
    std::vector<BakedBatch> batches;  // opaque batches first, then blend batches

    uint32_t node_count{0};
    uint32_t pose_rows{0};
    /// Row-major RGBA32F pose texture: width = node_count * 3, height = pose_rows.
    /// For node n at row r, 3 RGBA32F texels store rows 0, 1, 2 of the affine 4x3 node-to-model matrix.
    std::vector<float> pose_rgba32f;
    std::vector<BakedClip> clips;
    std::vector<std::vector<uint8_t>> embedded_pngs;

    std::array<float, 3> bbox_min{0.0f, 0.0f, 0.0f};
    std::array<float, 3> bbox_max{0.0f, 0.0f, 0.0f};
    std::array<float, 3> size{0.0f, 0.0f, 0.0f};
    bool has_fire_emitter{false};
    std::array<float, 3> fire_min{0.0f, 0.0f, 0.0f};
    std::array<float, 3> fire_max{0.0f, 0.0f, 0.0f};
    bool has_spark_emitter{false};
    std::array<float, 3> spark_center{0.0f, 0.0f, 0.0f};
    float spark_radius{0.06f};
    bool has_blend{false};
    bool is_jello{false};
    float eyelid_closed_angle{0.0f};  // Max local +X eyelid closure radians extracted from "Blink" clip
    std::vector<EyelidBlink> eyelid_blinks;  // Translation/scale lids ("Closing lid N", "eyelid_left") from "Blink"

    const BakedClip* find_clip(std::string_view lower_name) const noexcept;
};

/// Parses a glTF 2.0 `.glb` buffer via cgltf, merges rigid-node primitives into texture-grouped batches,
/// tags each vertex with `node_idx` and 2-bit `team_slot` (from `extras.team_slot` or material name),
/// and bakes all rigid-node animation clips into an RGBA32F mat4x3 pose texture.
/// When `strip_root_xz` is true, horizontal XZ translation is removed from the `"root"` bone while preserving
/// vertical Y lift and tumble rotation.
bool bake_glb_cpu(const uint8_t* glb_bytes,
                  size_t glb_size,
                  bool strip_root_xz,
                  BakedGltfCpu& out,
                  std::string* error_out = nullptr,
                  float sample_fps = 30.0f,
                  std::string_view item = {});

enum class TextureKind3D : uint8_t {
    Base = 0,
    Normal = 1,
    MetallicRoughness = 2
};

/// Shared GL Texture2DArray library resolving external `.glb` `images[].uri` from `textures_3d.pack`
/// into 3 single-bind texture arrays (base SRGB, normal RGBA8, roughness/metallic RG8) so every
/// model's opaque materials collapse into a single instanced draw call.
class TextureLibrary3D {
public:
    static constexpr int32_t kArrayTexSize = 256;
    static constexpr int32_t kArrayMipLevels = 9;  // 256 -> 1

    TextureLibrary3D() = default;
    ~TextureLibrary3D();

    TextureLibrary3D(const TextureLibrary3D&) = delete;
    TextureLibrary3D& operator=(const TextureLibrary3D&) = delete;

    bool init(const ModelPack* textures_pack);
    void shutdown() noexcept;

    uint32_t resolve_pack_layer(const std::string& uri, TextureKind3D kind);
    uint32_t create_png_layer(const uint8_t* png_bytes, size_t png_size, TextureKind3D kind);

    gl::GLuint base_array() const noexcept { return arrays_[0]; }
    gl::GLuint normal_array() const noexcept { return arrays_[1]; }
    gl::GLuint mr_array() const noexcept { return arrays_[2]; }
    gl::GLuint fallback_white() const noexcept { return white_tex_; }
    uint64_t approx_vram_bytes() const noexcept { return vram_bytes_; }

    /// Layers currently allocated / handed out per array (layer 0 is the solid fallback and is never handed out).
    uint32_t layer_capacity(TextureKind3D kind) const noexcept { return array_cap_[static_cast<size_t>(kind) % 3u]; }
    uint32_t layers_used(TextureKind3D kind) const noexcept { return next_layer_[static_cast<size_t>(kind) % 3u] - 1u; }
    /// Times a decodable texture could not get its own layer and silently fell back to layer 0 (solid white albedo).
    /// The arrays now grow on demand, so this stays 0 unless the driver refuses to allocate a larger array.
    uint32_t overflow_count() const noexcept { return overflow_count_; }
    /// Number of times an array was re-allocated larger because the library ran out of layers.
    uint32_t grow_count() const noexcept { return grow_count_; }
    /// The next capacity the library would grow to from `cap` layers (0 when `cap` already is the limit).
    static constexpr uint32_t next_array_capacity(uint32_t cap, uint32_t max_layers) noexcept {
        if (cap >= max_layers) return 0u;
        const uint32_t step = cap / 2u > 64u ? cap / 2u : 64u;
        return cap + step < max_layers ? cap + step : max_layers;
    }

private:
    bool upload_rgba_to_layer(TextureKind3D kind, uint32_t layer, const uint8_t* rgba, int32_t w, int32_t h);
    void fill_fallback_layer(size_t ki);
    bool grow_array(size_t ki);

    const ModelPack* pack_{nullptr};
    gl::GLuint arrays_[3]{0u, 0u, 0u};
    uint32_t array_cap_[3]{0u, 0u, 0u};
    uint32_t next_layer_[3]{1u, 1u, 1u};
    uint32_t max_layers_{256u};
    uint32_t overflow_count_{0u};
    uint32_t grow_count_{0u};
    // Source PNG of every handed-out layer (index = layer; layer 0 is empty) so an array that outgrows its
    // capacity can be re-created larger and refilled without touching the model packs again.
    std::vector<std::vector<uint8_t>> layer_png_[3];
    gl::GLuint white_tex_{0u};
    std::unordered_map<std::string, uint32_t> layer_cache_;
    uint64_t vram_bytes_{0u};
};

struct GlDrawBatch {
    uint32_t first_index{0};
    uint32_t index_count{0};
    bool is_blend{false};
    bool double_sided{false};
};

/// GPU-resident instanced rigid-node model asset with RGBA32F pose texture and MaterialBlock UBO.
class GlModelAsset {
public:
    GlModelAsset() = default;
    ~GlModelAsset();

    GlModelAsset(const GlModelAsset&) = delete;
    GlModelAsset& operator=(const GlModelAsset&) = delete;
    GlModelAsset(GlModelAsset&& other) noexcept;
    GlModelAsset& operator=(GlModelAsset&& other) noexcept;

    bool upload(const BakedGltfCpu& cpu, TextureLibrary3D& tex_lib, gl::GLuint shared_instance_vbo);
    void destroy() noexcept;

    bool valid() const noexcept { return vao_ != 0u && (pose_rows_ == 0u || pose_tex_ != 0u); }
    gl::GLuint vao() const noexcept { return vao_; }
    gl::GLuint pose_tex() const noexcept { return pose_tex_; }
    const GlUniformBuffer& material_ubo() const noexcept { return material_ubo_; }
    uint32_t pose_rows() const noexcept { return pose_rows_; }
    uint32_t opaque_index_count() const noexcept { return opaque_index_count_; }
    const std::vector<GlDrawBatch>& batches() const noexcept { return batches_; }
    const std::vector<BakedClip>& clips() const noexcept { return clips_; }
    const std::array<float, 3>& bbox_min() const noexcept { return bbox_min_; }
    const std::array<float, 3>& size() const noexcept { return size_; }
    bool has_fire_emitter() const noexcept { return has_fire_emitter_; }
    const std::array<float, 3>& fire_min() const noexcept { return fire_min_; }
    const std::array<float, 3>& fire_max() const noexcept { return fire_max_; }
    bool has_spark_emitter() const noexcept { return has_spark_emitter_; }
    const std::array<float, 3>& spark_center() const noexcept { return spark_center_; }
    float spark_radius() const noexcept { return spark_radius_; }
    bool has_blend() const noexcept { return has_blend_; }
    bool is_jello() const noexcept { return is_jello_; }
    float eyelid_closed_angle() const noexcept { return eyelid_closed_angle_; }
    const std::vector<EyelidBlink>& eyelid_blinks() const noexcept { return eyelid_blinks_; }
    /// True when the per-ant procedural blink overlay can drive this model's eyelids.
    bool has_eyelid_blink() const noexcept { return eyelid_closed_angle_ > 0.01f || !eyelid_blinks_.empty(); }
    uint64_t approx_vram_bytes() const noexcept { return vram_bytes_; }

    const BakedClip* find_clip(std::string_view lower_name) const noexcept;

private:
    gl::GLuint vao_{0};
    gl::GLuint vbo_{0};
    gl::GLuint ibo_{0};
    gl::GLuint pose_tex_{0};
    GlUniformBuffer material_ubo_;
    std::vector<GlDrawBatch> batches_;
    std::vector<BakedClip> clips_;
    uint32_t pose_rows_{0};
    uint32_t opaque_index_count_{0};
    std::array<float, 3> bbox_min_{0.0f, 0.0f, 0.0f};
    std::array<float, 3> size_{0.0f, 0.0f, 0.0f};
    bool has_fire_emitter_{false};
    std::array<float, 3> fire_min_{0.0f, 0.0f, 0.0f};
    std::array<float, 3> fire_max_{0.0f, 0.0f, 0.0f};
    bool has_spark_emitter_{false};
    std::array<float, 3> spark_center_{0.0f, 0.0f, 0.0f};
    float spark_radius_{0.06f};
    bool has_blend_{false};
    bool is_jello_{false};
    float eyelid_closed_angle_{0.0f};
    std::vector<EyelidBlink> eyelid_blinks_;
    uint64_t vram_bytes_{0};
};

}  // namespace ants::app::render3d
