#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/png_decode.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <unordered_map>

namespace ants::app::render3d {

namespace {

gl::GLuint upload_rgba8_1x1(const uint8_t rgba[4]) {
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2D, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), 1, 1, 0,
                     gl::kRgba, gl::kUnsignedByte, rgba);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::bind_texture(gl::kTexture2D, 0u);
    return tex;
}

void resample_rgba_wrap(const uint8_t* src, int32_t sw, int32_t sh,
                        uint8_t* dst, int32_t dw, int32_t dh) {
    if (sw == dw && sh == dh) {
        std::memcpy(dst, src, static_cast<size_t>(dw) * static_cast<size_t>(dh) * 4u);
        return;
    }
    const float sx_scale = static_cast<float>(sw) / static_cast<float>(dw);
    const float sy_scale = static_cast<float>(sh) / static_cast<float>(dh);
    for (int32_t y = 0; y < dh; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) * sy_scale - 0.5f;
        const int32_t y0_raw = static_cast<int32_t>(std::floor(fy));
        const float ty = fy - static_cast<float>(y0_raw);
        const int32_t y0 = ((y0_raw % sh) + sh) % sh;
        const int32_t y1 = (y0 + 1) % sh;
        for (int32_t x = 0; x < dw; ++x) {
            const float fx = (static_cast<float>(x) + 0.5f) * sx_scale - 0.5f;
            const int32_t x0_raw = static_cast<int32_t>(std::floor(fx));
            const float tx = fx - static_cast<float>(x0_raw);
            const int32_t x0 = ((x0_raw % sw) + sw) % sw;
            const int32_t x1 = (x0 + 1) % sw;

            const uint8_t* p00 = src + (static_cast<size_t>(y0) * static_cast<size_t>(sw) + static_cast<size_t>(x0)) * 4u;
            const uint8_t* p10 = src + (static_cast<size_t>(y0) * static_cast<size_t>(sw) + static_cast<size_t>(x1)) * 4u;
            const uint8_t* p01 = src + (static_cast<size_t>(y1) * static_cast<size_t>(sw) + static_cast<size_t>(x0)) * 4u;
            const uint8_t* p11 = src + (static_cast<size_t>(y1) * static_cast<size_t>(sw) + static_cast<size_t>(x1)) * 4u;
            uint8_t* out = dst + (static_cast<size_t>(y) * static_cast<size_t>(dw) + static_cast<size_t>(x)) * 4u;

            const float w00 = (1.0f - tx) * (1.0f - ty);
            const float w10 = tx * (1.0f - ty);
            const float w01 = (1.0f - tx) * ty;
            const float w11 = tx * ty;
            for (int c = 0; c < 4; ++c) {
                const float v = static_cast<float>(p00[c]) * w00 +
                                static_cast<float>(p10[c]) * w10 +
                                static_cast<float>(p01[c]) * w01 +
                                static_cast<float>(p11[c]) * w11;
                out[c] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(v)), 0, 255));
            }
        }
    }
}

void box_downsample_2x(const uint8_t* src, int32_t sw, int32_t sh, uint8_t* dst) {
    const int32_t dw = std::max(1, sw / 2);
    const int32_t dh = std::max(1, sh / 2);
    for (int32_t y = 0; y < dh; ++y) {
        const int32_t sy0 = std::min(y * 2, sh - 1);
        const int32_t sy1 = std::min(y * 2 + 1, sh - 1);
        for (int32_t x = 0; x < dw; ++x) {
            const int32_t sx0 = std::min(x * 2, sw - 1);
            const int32_t sx1 = std::min(x * 2 + 1, sw - 1);
            const uint8_t* p00 = src + (static_cast<size_t>(sy0) * static_cast<size_t>(sw) + static_cast<size_t>(sx0)) * 4u;
            const uint8_t* p10 = src + (static_cast<size_t>(sy0) * static_cast<size_t>(sw) + static_cast<size_t>(sx1)) * 4u;
            const uint8_t* p01 = src + (static_cast<size_t>(sy1) * static_cast<size_t>(sw) + static_cast<size_t>(sx0)) * 4u;
            const uint8_t* p11 = src + (static_cast<size_t>(sy1) * static_cast<size_t>(sw) + static_cast<size_t>(sx1)) * 4u;
            uint8_t* out = dst + (static_cast<size_t>(y) * static_cast<size_t>(dw) + static_cast<size_t>(x)) * 4u;
            for (int c = 0; c < 4; ++c) {
                const uint32_t sum = static_cast<uint32_t>(p00[c]) + static_cast<uint32_t>(p10[c]) +
                                     static_cast<uint32_t>(p01[c]) + static_cast<uint32_t>(p11[c]) + 2u;
                out[c] = static_cast<uint8_t>(sum >> 2);
            }
        }
    }
}

// The PBR shader only consumes roughness and metallic. Preserve both at
// full precision and resolution, leaving room for bite geometry on large maps.
constexpr gl::GLenum kRg8 = 0x822Bu;
constexpr gl::GLenum kRg = 0x8227u;
constexpr bool is_mr(size_t kind) { return kind == static_cast<size_t>(TextureKind3D::MetallicRoughness); }

gl::GLuint create_empty_array(uint32_t layers, size_t kind) {
    const bool srgb = kind == static_cast<size_t>(TextureKind3D::Base);
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2DArray, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    const gl::GLint internal_fmt = static_cast<gl::GLint>(srgb ? gl::kSrgb8Alpha8 : (is_mr(kind) ? kRg8 : gl::kRgba8));
    int32_t side = TextureLibrary3D::kArrayTexSize;
    for (int32_t lvl = 0; lvl < TextureLibrary3D::kArrayMipLevels; ++lvl) {
        gl::tex_image_3d(gl::kTexture2DArray, lvl, internal_fmt,
                         side, side, static_cast<gl::GLsizei>(layers), 0,
                         is_mr(kind) ? kRg : gl::kRgba, gl::kUnsignedByte, nullptr);
        side = std::max(1, side / 2);
    }
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinearMipmapLinear));
    // Apply anisotropic filtering only to sRGB albedo arrays; keep isotropic trilinear filtering on linear
    // normal/roughness maps so grazing wet/clearcoat surfaces avoid specular aliasing and normal darkening.
    if (srgb) {
        gl::apply_anisotropy(gl::kTexture2DArray, 8.0f);
    }
    gl::bind_texture(gl::kTexture2DArray, 0u);
    return tex;
}

}  // namespace

// ============================================================================
// TextureLibrary3D
// ============================================================================

TextureLibrary3D::~TextureLibrary3D() {
    shutdown();
}

bool TextureLibrary3D::init(const ModelPack* textures_pack) {
    shutdown();
    if (!gl::loaded()) return false;
    pack_ = textures_pack;

    uint32_t counts[3] = {0u, 0u, 0u};
    if (pack_ != nullptr && pack_->valid()) {
        for (const PackEntry& e : pack_->entries()) {
            if (e.name.find("normal") != std::string::npos) ++counts[1];
            else if (e.name.find("metallicRoughness") != std::string::npos) ++counts[2];
            else ++counts[0];
        }
    }

    const uint8_t white_px[4] = {255u, 255u, 255u, 255u};
    white_tex_ = upload_rgba8_1x1(white_px);
    if (white_tex_ == 0u) return false;

    // GL guarantees at least 256 array layers (ES 3.0) and typically 2048; never allocate beyond what the driver offers.
    constexpr gl::GLenum kMaxArrayTextureLayers = 0x88FFu;
    gl::GLint queried_layers = 0;
    gl::get_integerv(kMaxArrayTextureLayers, &queried_layers);
    max_layers_ = std::clamp<uint32_t>(queried_layers > 0 ? static_cast<uint32_t>(queried_layers) : 256u, 256u, 2048u);
    overflow_count_ = 0u;
    grow_count_ = 0u;

    vram_bytes_ = 4u;
    for (size_t k = 0; k < 3; ++k) {
        const uint32_t cap = std::clamp<uint32_t>(counts[k] + 4u, 8u, 128u);
        arrays_[k] = create_empty_array(cap, k);
        if (arrays_[k] == 0u) {
            shutdown();
            return false;
        }
        array_cap_[k] = cap;
        next_layer_[k] = 1u;
        layer_png_[k].assign(1u, std::vector<uint8_t>{});
        fill_fallback_layer(static_cast<size_t>(k));

        const uint64_t base_bytes = static_cast<uint64_t>(cap) *
                                    static_cast<uint64_t>(kArrayTexSize) *
                                    static_cast<uint64_t>(kArrayTexSize) * (is_mr(k) ? 2ull : 4ull);
        vram_bytes_ += base_bytes + base_bytes / 3ull;
    }
    return true;
}

void TextureLibrary3D::shutdown() noexcept {
    if (gl::loaded()) {
        for (int k = 0; k < 3; ++k) {
            if (arrays_[k] != 0u) gl::delete_textures(1, &arrays_[k]);
        }
        if (white_tex_ != 0u) gl::delete_textures(1, &white_tex_);
    }
    for (int k = 0; k < 3; ++k) {
        arrays_[k] = 0u;
        array_cap_[k] = 0u;
        next_layer_[k] = 1u;
        layer_png_[k].clear();
    }
    white_tex_ = 0u;
    layer_cache_.clear();
    pack_ = nullptr;
    vram_bytes_ = 0u;
}

bool TextureLibrary3D::upload_rgba_to_layer(TextureKind3D kind, uint32_t layer,
                                            const uint8_t* rgba, int32_t w, int32_t h) {
    const size_t ki = static_cast<size_t>(kind);
    if (ki >= 3u || arrays_[ki] == 0u || layer >= array_cap_[ki] || rgba == nullptr || w <= 0 || h <= 0) {
        return false;
    }

    std::vector<uint8_t> cur(static_cast<size_t>(kArrayTexSize) * static_cast<size_t>(kArrayTexSize) * 4u);
    resample_rgba_wrap(rgba, w, h, cur.data(), kArrayTexSize, kArrayTexSize);

    std::vector<uint8_t> next(cur.size() / 4u + 4u);
    std::vector<uint8_t> rg(is_mr(ki) ? cur.size()/2u : 0u);
    gl::bind_texture(gl::kTexture2DArray, arrays_[ki]);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    int32_t lw = kArrayTexSize;
    int32_t lh = kArrayTexSize;
    for (int32_t lvl = 0; lvl < kArrayMipLevels; ++lvl) {
        if (is_mr(ki)) {
            const size_t pixels = static_cast<size_t>(lw) * static_cast<size_t>(lh);
            for (size_t i = 0; i < pixels; ++i) {
                rg[2*i] = cur[4*i+1];     // glTF G = roughness
                rg[2*i+1] = cur[4*i+2];   // glTF B = metallic
            }
        }
        gl::tex_sub_image_3d(gl::kTexture2DArray, lvl,
                             0, 0, static_cast<gl::GLint>(layer),
                             lw, lh, 1,
                             is_mr(ki) ? kRg : gl::kRgba, gl::kUnsignedByte, is_mr(ki) ? rg.data() : cur.data());
        if (lvl + 1 < kArrayMipLevels) {
            box_downsample_2x(cur.data(), lw, lh, next.data());
            lw = std::max(1, lw / 2);
            lh = std::max(1, lh / 2);
            cur.swap(next);
        }
    }
    gl::bind_texture(gl::kTexture2DArray, 0u);
    return true;
}

uint32_t TextureLibrary3D::create_png_layer(const uint8_t* png_bytes, size_t png_size, TextureKind3D kind) {
    const size_t ki = static_cast<size_t>(kind);
    if (!gl::loaded() || ki >= 3u || png_bytes == nullptr || png_size == 0u) {
        return 0u;
    }
    uint64_t h = UINT64_C(14695981039346656037);
    for (size_t i = 0u; i < png_size; ++i) {
        h ^= static_cast<uint64_t>(png_bytes[i]);
        h *= UINT64_C(1099511628211);
    }
    const std::string dedup_key = "#png|" + std::to_string(static_cast<unsigned>(kind)) + "|" +
                                  std::to_string(png_size) + "|" + std::to_string(h);
    auto it = layer_cache_.find(dedup_key);
    if (it != layer_cache_.end()) return it->second;
    DecodedImage img{};
    if (!decode_png_rgba(png_bytes, png_size, img) || img.width <= 0 || img.height <= 0) return 0u;
    // A level can reference more distinct textures than the array was sized for. Grow the array instead of
    // silently handing out the solid-white fallback layer (the "white food" bug on ISLANDS.LVL).
    if (next_layer_[ki] >= array_cap_[ki] && !grow_array(ki)) {
        ++overflow_count_;
        return 0u;
    }
    const uint32_t layer = next_layer_[ki];
    if (!upload_rgba_to_layer(kind, layer, img.rgba.data(), img.width, img.height)) return 0u;
    layer_png_[ki].resize(static_cast<size_t>(layer) + 1u);
    layer_png_[ki][layer].assign(png_bytes, png_bytes + png_size);
    ++next_layer_[ki];
    layer_cache_.emplace(dedup_key, layer);
    return layer;
}

void TextureLibrary3D::fill_fallback_layer(size_t ki) {
    // Layer 0 is the neutral fallback for untextured materials: white albedo / ORM, flat tangent-space normal.
    const uint8_t fill[4] = {static_cast<uint8_t>(ki == 1u ? 128u : 255u), static_cast<uint8_t>(ki == 1u ? 128u : 255u),
                             255u, 255u};
    std::vector<uint8_t> solid(static_cast<size_t>(kArrayTexSize) * static_cast<size_t>(kArrayTexSize) * 4u);
    for (size_t i = 0; i < solid.size(); i += 4u) {
        solid[i + 0u] = fill[0];
        solid[i + 1u] = fill[1];
        solid[i + 2u] = fill[2];
        solid[i + 3u] = fill[3];
    }
    upload_rgba_to_layer(static_cast<TextureKind3D>(ki), 0u, solid.data(), kArrayTexSize, kArrayTexSize);
}

bool TextureLibrary3D::grow_array(size_t ki) {
    if (ki >= 3u || arrays_[ki] == 0u) return false;
    const uint32_t new_cap = next_array_capacity(array_cap_[ki], max_layers_);
    if (new_cap == 0u) return false;
    const gl::GLuint fresh = create_empty_array(new_cap, ki);
    if (fresh == 0u) return false;

    // Re-create the array larger and refill it from the stored source PNGs. Layer indices stay identical, so every
    // material already uploaded keeps pointing at the right texture.
    const gl::GLuint old_array = arrays_[ki];
    const uint32_t old_cap = array_cap_[ki];
    arrays_[ki] = fresh;
    array_cap_[ki] = new_cap;
    fill_fallback_layer(ki);
    for (uint32_t layer = 1u; layer < next_layer_[ki] && layer < layer_png_[ki].size(); ++layer) {
        const std::vector<uint8_t>& png = layer_png_[ki][layer];
        DecodedImage img{};
        if (png.empty() || !decode_png_rgba(png.data(), png.size(), img) || img.width <= 0 || img.height <= 0) continue;
        upload_rgba_to_layer(static_cast<TextureKind3D>(ki), layer, img.rgba.data(), img.width, img.height);
    }
    gl::delete_textures(1, &old_array);

    const uint64_t layer_bytes = static_cast<uint64_t>(kArrayTexSize) * static_cast<uint64_t>(kArrayTexSize) * (is_mr(ki) ? 2ull : 4ull);
    const uint64_t added = static_cast<uint64_t>(new_cap - old_cap) * layer_bytes;
    vram_bytes_ += added + added / 3ull;
    ++grow_count_;
    return true;
}

uint32_t TextureLibrary3D::resolve_pack_layer(const std::string& uri, TextureKind3D kind) {
    if (uri.empty() || pack_ == nullptr) return 0u;
    const std::string key = std::to_string(static_cast<unsigned>(kind)) + "|" + uri;
    auto it = layer_cache_.find(key);
    if (it != layer_cache_.end()) return it->second;

    const uint8_t* data = nullptr;
    size_t size = 0u;
    if (!pack_->read_entry(uri, data, size)) {
        layer_cache_.emplace(key, 0u);
        return 0u;
    }
    const uint32_t layer = create_png_layer(data, size, kind);
    layer_cache_.emplace(key, layer);
    return layer;
}

// ============================================================================
// GlModelAsset
// ============================================================================

GlModelAsset::~GlModelAsset() {
    destroy();
}

GlModelAsset::GlModelAsset(GlModelAsset&& other) noexcept
    : vao_(other.vao_),
      vbo_(other.vbo_),
      ibo_(other.ibo_),
      pose_tex_(other.pose_tex_),
      material_ubo_(std::move(other.material_ubo_)),
      batches_(std::move(other.batches_)),
      clips_(std::move(other.clips_)),
      pose_rows_(other.pose_rows_),
      opaque_index_count_(other.opaque_index_count_),
      bbox_min_(other.bbox_min_),
      size_(other.size_),
      has_fire_emitter_(other.has_fire_emitter_),
      fire_min_(other.fire_min_),
      fire_max_(other.fire_max_),
      has_spark_emitter_(other.has_spark_emitter_),
      spark_center_(other.spark_center_),
      spark_radius_(other.spark_radius_),
      has_blend_(other.has_blend_),
      is_jello_(other.is_jello_),
      eyelid_closed_angle_(other.eyelid_closed_angle_),
      eyelid_blinks_(std::move(other.eyelid_blinks_)),
      vram_bytes_(other.vram_bytes_) {
    other.vao_ = other.vbo_ = other.ibo_ = other.pose_tex_ = 0u;
    other.pose_rows_ = 0u;
    other.opaque_index_count_ = 0u;
    other.has_fire_emitter_ = false;
    other.has_spark_emitter_ = false;
    other.eyelid_closed_angle_ = 0.0f;
    other.vram_bytes_ = 0u;
}

GlModelAsset& GlModelAsset::operator=(GlModelAsset&& other) noexcept {
    if (this != &other) {
        destroy();
        vao_ = other.vao_;
        vbo_ = other.vbo_;
        ibo_ = other.ibo_;
        pose_tex_ = other.pose_tex_;
        material_ubo_ = std::move(other.material_ubo_);
        batches_ = std::move(other.batches_);
        clips_ = std::move(other.clips_);
        pose_rows_ = other.pose_rows_;
        opaque_index_count_ = other.opaque_index_count_;
        bbox_min_ = other.bbox_min_;
        size_ = other.size_;
        has_fire_emitter_ = other.has_fire_emitter_;
        fire_min_ = other.fire_min_;
        fire_max_ = other.fire_max_;
        has_spark_emitter_ = other.has_spark_emitter_;
        spark_center_ = other.spark_center_;
        spark_radius_ = other.spark_radius_;
        has_blend_ = other.has_blend_;
        is_jello_ = other.is_jello_;
        eyelid_closed_angle_ = other.eyelid_closed_angle_;
        eyelid_blinks_ = std::move(other.eyelid_blinks_);
        vram_bytes_ = other.vram_bytes_;
        other.vao_ = other.vbo_ = other.ibo_ = other.pose_tex_ = 0u;
        other.pose_rows_ = 0u;
        other.opaque_index_count_ = 0u;
        other.has_fire_emitter_ = false;
        other.has_spark_emitter_ = false;
        other.eyelid_closed_angle_ = 0.0f;
        other.vram_bytes_ = 0u;
    }
    return *this;
}

bool GlModelAsset::upload(const BakedGltfCpu& cpu, TextureLibrary3D& tex_lib, gl::GLuint shared_instance_vbo) {
    destroy();
    if (!gl::loaded() || cpu.vertices.empty() || cpu.indices.empty() || cpu.node_count == 0u) {
        return false;
    }

    gl::gen_vertex_arrays(1, &vao_);
    gl::gen_buffers(1, &vbo_);
    gl::gen_buffers(1, &ibo_);
    if (vao_ == 0u || vbo_ == 0u || ibo_ == 0u) {
        destroy();
        return false;
    }

    gl::bind_vertex_array(vao_);
    gl::bind_buffer(gl::kArrayBuffer, vbo_);
    const size_t vbo_bytes = cpu.vertices.size() * sizeof(RigidVertex);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(vbo_bytes), cpu.vertices.data(), gl::kStaticDraw);

    const gl::GLsizei vstride = static_cast<gl::GLsizei>(sizeof(RigidVertex));
    gl::enable_vertex_attrib_array(0);
    gl::vertex_attrib_pointer(0, 3, gl::kFloat, gl::kFalse, vstride, reinterpret_cast<const void*>(offsetof(RigidVertex, px)));
    gl::enable_vertex_attrib_array(1);
    gl::vertex_attrib_pointer(1, 3, gl::kFloat, gl::kFalse, vstride, reinterpret_cast<const void*>(offsetof(RigidVertex, nx)));
    gl::enable_vertex_attrib_array(2);
    gl::vertex_attrib_pointer(2, 2, gl::kFloat, gl::kFalse, vstride, reinterpret_cast<const void*>(offsetof(RigidVertex, u)));
    gl::enable_vertex_attrib_array(3);
    gl::vertex_attrib_pointer(3, 4, gl::kUnsignedByte, gl::kTrue, vstride, reinterpret_cast<const void*>(offsetof(RigidVertex, cr)));
    gl::enable_vertex_attrib_array(4);
    gl::vertex_attrib_i_pointer(4, 4, gl::kUnsignedByte, vstride, reinterpret_cast<const void*>(offsetof(RigidVertex, node_idx)));
    gl::enable_vertex_attrib_array(8);
    gl::vertex_attrib_i_pointer(8, 4, gl::kUnsignedShort, vstride, reinterpret_cast<const void*>(offsetof(RigidVertex, j0)));
    gl::enable_vertex_attrib_array(9);
    gl::vertex_attrib_pointer(9, 4, gl::kUnsignedByte, gl::kTrue, vstride, reinterpret_cast<const void*>(offsetof(RigidVertex, w0)));

    // Pre-configure instanced attribute slots 5, 6, 7 (divisor = 1) on the shared instance VBO.
    if (shared_instance_vbo != 0u) {
        gl::bind_buffer(gl::kArrayBuffer, shared_instance_vbo);
        const gl::GLsizei istride = static_cast<gl::GLsizei>(sizeof(InstanceData3D));
        gl::enable_vertex_attrib_array(5);
        gl::vertex_attrib_pointer(5, 4, gl::kFloat, gl::kFalse, istride, reinterpret_cast<const void*>(0));
        gl::vertex_attrib_divisor(5, 1);
        gl::enable_vertex_attrib_array(6);
        gl::vertex_attrib_pointer(6, 4, gl::kFloat, gl::kFalse, istride, reinterpret_cast<const void*>(16));
        gl::vertex_attrib_divisor(6, 1);
        gl::enable_vertex_attrib_array(7);
        gl::vertex_attrib_pointer(7, 4, gl::kFloat, gl::kFalse, istride, reinterpret_cast<const void*>(32));
        gl::vertex_attrib_divisor(7, 1);
    }

    gl::bind_buffer(gl::kElementArrayBuffer, ibo_);
    const size_t ibo_bytes = cpu.indices.size() * sizeof(uint32_t);
    gl::buffer_data(gl::kElementArrayBuffer, static_cast<gl::GLsizeiptr>(ibo_bytes), cpu.indices.data(), gl::kStaticDraw);
    gl::bind_vertex_array(0u);

    // Resolve material textures into TextureLibrary3D 2D array layers and upload MaterialBlockUbo.
    MaterialBlockUbo mat_ubo = cpu.material_ubo;
    std::unordered_map<int64_t, uint32_t> emb_cache;
    auto resolve_emb = [&](int32_t emb_idx, TextureKind3D kind) -> uint32_t {
        if (emb_idx < 0 || static_cast<size_t>(emb_idx) >= cpu.embedded_pngs.size()) return 0u;
        const int64_t key = (static_cast<int64_t>(emb_idx) << 2) | static_cast<int64_t>(kind);
        auto it = emb_cache.find(key);
        if (it != emb_cache.end()) return it->second;
        const auto& png = cpu.embedded_pngs[static_cast<size_t>(emb_idx)];
        const uint32_t layer = tex_lib.create_png_layer(png.data(), png.size(), kind);
        emb_cache.emplace(key, layer);
        return layer;
    };

    const uint32_t mc = std::min<uint32_t>(cpu.material_count, kMaxMaterialsPerAsset);
    for (uint32_t mi = 0; mi < mc; ++mi) {
        const BakedMatTexRef& tref = cpu.material_tex_refs[mi];
        const uint32_t bl = !tref.base_uri.empty()
            ? tex_lib.resolve_pack_layer(tref.base_uri, TextureKind3D::Base)
            : resolve_emb(tref.emb_base, TextureKind3D::Base);
        const uint32_t nl = !tref.normal_uri.empty()
            ? tex_lib.resolve_pack_layer(tref.normal_uri, TextureKind3D::Normal)
            : resolve_emb(tref.emb_normal, TextureKind3D::Normal);
        const uint32_t ml = !tref.mr_uri.empty()
            ? tex_lib.resolve_pack_layer(tref.mr_uri, TextureKind3D::MetallicRoughness)
            : resolve_emb(tref.emb_mr, TextureKind3D::MetallicRoughness);
        mat_ubo.tex_layers[mi][0] = static_cast<float>(bl);
        mat_ubo.tex_layers[mi][1] = static_cast<float>(nl);
        mat_ubo.tex_layers[mi][2] = static_cast<float>(ml);
        mat_ubo.tex_layers[mi][3] = 0.0f;
    }

    if (!material_ubo_.create(sizeof(MaterialBlockUbo), &mat_ubo, gl::kStaticDraw)) {
        destroy();
        return false;
    }

    // Upload RGBA32F pose texture ONLY for animated assets (pose_rows > 0).
    // Static rest-pose assets bake node transforms into vertex positions/normals with pose_rows_ == 0 and pose_tex_ == 0.
    uint64_t pose_bytes = 0ull;
    if (cpu.pose_rows > 0u && !cpu.pose_rgba32f.empty()) {
        gl::gen_textures(1, &pose_tex_);
        if (pose_tex_ == 0u) {
            destroy();
            return false;
        }
        const gl::GLsizei pose_w = static_cast<gl::GLsizei>(cpu.node_count * 3u);
        const gl::GLsizei pose_h = static_cast<gl::GLsizei>(cpu.pose_rows);
        gl::bind_texture(gl::kTexture2D, pose_tex_);
        gl::pixel_store_i(gl::kUnpackAlignment, 1);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba32f), pose_w, pose_h, 0,
                         gl::kRgba, gl::kFloat, cpu.pose_rgba32f.data());
        gl::bind_texture(gl::kTexture2D, 0u);
        pose_bytes = static_cast<uint64_t>(pose_w) * static_cast<uint64_t>(pose_h) * 16ull;
    } else {
        pose_tex_ = 0u;
    }

    opaque_index_count_ = 0u;
    batches_.reserve(cpu.batches.size());
    for (const BakedBatch& bb : cpu.batches) {
        GlDrawBatch db{bb.first_index, bb.index_count, bb.is_blend, bb.double_sided};
        if (!db.is_blend && db.first_index == opaque_index_count_) {
            opaque_index_count_ += db.index_count;
        }
        batches_.push_back(db);
    }

    clips_ = cpu.clips;
    pose_rows_ = cpu.pose_rows;
    bbox_min_ = cpu.bbox_min;
    size_ = cpu.size;
    has_fire_emitter_ = cpu.has_fire_emitter;
    fire_min_ = cpu.fire_min;
    fire_max_ = cpu.fire_max;
    has_spark_emitter_ = cpu.has_spark_emitter;
    spark_center_ = cpu.spark_center;
    spark_radius_ = cpu.spark_radius;
    has_blend_ = cpu.has_blend;
    is_jello_ = cpu.is_jello;
    eyelid_closed_angle_ = cpu.eyelid_closed_angle;
    eyelid_blinks_ = cpu.eyelid_blinks;
    vram_bytes_ = vbo_bytes + ibo_bytes + sizeof(MaterialBlockUbo) + pose_bytes;
    return true;
}

void GlModelAsset::destroy() noexcept {
    if (gl::loaded()) {
        if (pose_tex_ != 0u) gl::delete_textures(1, &pose_tex_);
        if (ibo_ != 0u) gl::delete_buffers(1, &ibo_);
        if (vbo_ != 0u) gl::delete_buffers(1, &vbo_);
        if (vao_ != 0u) gl::delete_vertex_arrays(1, &vao_);
    }
    material_ubo_.destroy();
    batches_.clear();
    clips_.clear();
    vao_ = vbo_ = ibo_ = pose_tex_ = 0u;
    pose_rows_ = 0u;
    opaque_index_count_ = 0u;
    has_fire_emitter_ = false;
    has_spark_emitter_ = false;
    has_blend_ = false;
    is_jello_ = false;
    eyelid_closed_angle_ = 0.0f;
    eyelid_blinks_.clear();
    vram_bytes_ = 0u;
}

const BakedClip* GlModelAsset::find_clip(std::string_view lower_name) const noexcept {
    for (const BakedClip& c : clips_) {
        if (c.key_lower == lower_name) return &c;
    }
    return nullptr;
}

}  // namespace ants::app::render3d
