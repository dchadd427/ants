#include "ants_app/render3d/gltf_asset.hpp"
#include "ants_app/png_decode.hpp"

#include <cstddef>
#include <unordered_map>

namespace ants::app::render3d {

namespace {

gl::GLuint upload_rgba8_texture(const uint8_t* rgba, int32_t w, int32_t h, bool srgb, bool mipmaps) {
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2D, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    const gl::GLint internal_fmt = static_cast<gl::GLint>(srgb ? gl::kSrgb8Alpha8 : gl::kRgba8);
    gl::tex_image_2d(gl::kTexture2D, 0, internal_fmt, w, h, 0, gl::kRgba, gl::kUnsignedByte, rgba);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    if (mipmaps) {
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinearMipmapLinear));
        gl::generate_mipmap(gl::kTexture2D);
    } else {
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
    }
    gl::bind_texture(gl::kTexture2D, 0u);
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

    const uint8_t white[4] = {255u, 255u, 255u, 255u};
    const uint8_t flat_n[4] = {128u, 128u, 255u, 255u};
    white_tex_ = upload_rgba8_texture(white, 1, 1, false, false);
    flat_normal_tex_ = upload_rgba8_texture(flat_n, 1, 1, false, false);
    vram_bytes_ = 8u;
    return white_tex_ != 0u && flat_normal_tex_ != 0u;
}

void TextureLibrary3D::shutdown() noexcept {
    if (gl::loaded()) {
        for (const auto& kv : cache_) {
            if (kv.second != 0u) gl::delete_textures(1, &kv.second);
        }
        if (white_tex_ != 0u) gl::delete_textures(1, &white_tex_);
        if (flat_normal_tex_ != 0u) gl::delete_textures(1, &flat_normal_tex_);
    }
    cache_.clear();
    white_tex_ = 0u;
    flat_normal_tex_ = 0u;
    pack_ = nullptr;
    vram_bytes_ = 0u;
}

gl::GLuint TextureLibrary3D::create_png_texture(const uint8_t* png_bytes, size_t png_size, bool srgb, uint64_t* bytes_out) {
    if (!gl::loaded() || png_bytes == nullptr || png_size == 0u) return 0u;
    DecodedImage img{};
    if (!decode_png_rgba(png_bytes, png_size, img) || img.width <= 0 || img.height <= 0) return 0u;
    const gl::GLuint tex = upload_rgba8_texture(img.rgba.data(), img.width, img.height, srgb, true);
    if (tex != 0u && bytes_out != nullptr) {
        const uint64_t base = static_cast<uint64_t>(img.width) * static_cast<uint64_t>(img.height) * 4ull;
        *bytes_out = base + base / 3ull;  // include mip chain
    }
    return tex;
}

gl::GLuint TextureLibrary3D::resolve_pack_texture(const std::string& uri, bool srgb) {
    if (uri.empty() || pack_ == nullptr) return 0u;
    const std::string key = uri + (srgb ? "|s" : "|l");
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;

    const uint8_t* data = nullptr;
    size_t size = 0u;
    if (!pack_->read_entry(uri, data, size)) {
        cache_.emplace(key, 0u);
        return 0u;
    }
    uint64_t tex_bytes = 0u;
    const gl::GLuint tex = create_png_texture(data, size, srgb, &tex_bytes);
    vram_bytes_ += tex_bytes;
    cache_.emplace(key, tex);
    return tex;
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
      owned_textures_(std::move(other.owned_textures_)),
      batches_(std::move(other.batches_)),
      clips_(std::move(other.clips_)),
      pose_rows_(other.pose_rows_),
      opaque_index_count_(other.opaque_index_count_),
      bbox_min_(other.bbox_min_),
      size_(other.size_),
      has_blend_(other.has_blend_),
      is_jello_(other.is_jello_),
      vram_bytes_(other.vram_bytes_) {
    other.vao_ = other.vbo_ = other.ibo_ = other.pose_tex_ = 0u;
    other.pose_rows_ = 0u;
    other.opaque_index_count_ = 0u;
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
        owned_textures_ = std::move(other.owned_textures_);
        batches_ = std::move(other.batches_);
        clips_ = std::move(other.clips_);
        pose_rows_ = other.pose_rows_;
        opaque_index_count_ = other.opaque_index_count_;
        bbox_min_ = other.bbox_min_;
        size_ = other.size_;
        has_blend_ = other.has_blend_;
        is_jello_ = other.is_jello_;
        vram_bytes_ = other.vram_bytes_;
        other.vao_ = other.vbo_ = other.ibo_ = other.pose_tex_ = 0u;
        other.pose_rows_ = 0u;
        other.opaque_index_count_ = 0u;
        other.vram_bytes_ = 0u;
    }
    return *this;
}

bool GlModelAsset::upload(const BakedGltfCpu& cpu, TextureLibrary3D& tex_lib, gl::GLuint shared_instance_vbo) {
    destroy();
    if (!gl::loaded() || cpu.vertices.empty() || cpu.indices.empty() || cpu.node_count == 0u || cpu.pose_rows == 0u) {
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

    if (!material_ubo_.create(sizeof(MaterialBlockUbo), &cpu.material_ubo, gl::kStaticDraw)) {
        destroy();
        return false;
    }

    // Upload RGBA32F pose texture (strictly nearest / texelFetch — zero float-filtering extensions).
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

    // Resolve external textures from TextureLibrary3D or decode embedded buffer_view PNGs.
    std::unordered_map<int64_t, gl::GLuint> emb_cache;
    auto resolve_emb = [&](int32_t emb_idx, bool srgb) -> gl::GLuint {
        if (emb_idx < 0 || static_cast<size_t>(emb_idx) >= cpu.embedded_pngs.size()) return 0u;
        const int64_t key = (static_cast<int64_t>(emb_idx) << 1) | (srgb ? 1 : 0);
        auto it = emb_cache.find(key);
        if (it != emb_cache.end()) return it->second;
        const auto& png = cpu.embedded_pngs[static_cast<size_t>(emb_idx)];
        uint64_t tbytes = 0u;
        const gl::GLuint t = tex_lib.create_png_texture(png.data(), png.size(), srgb, &tbytes);
        if (t != 0u) {
            owned_textures_.push_back(t);
            vram_bytes_ += tbytes;
        }
        emb_cache.emplace(key, t);
        return t;
    };

    opaque_index_count_ = 0u;
    batches_.reserve(cpu.batches.size());
    for (const BakedBatch& bb : cpu.batches) {
        GlDrawBatch db{};
        db.first_index = bb.first_index;
        db.index_count = bb.index_count;
        db.is_blend = bb.is_blend;
        db.double_sided = bb.double_sided;

        gl::GLuint bt = !bb.base_tex_uri.empty() ? tex_lib.resolve_pack_texture(bb.base_tex_uri, true)
                                                 : resolve_emb(bb.embedded_base_idx, true);
        gl::GLuint nt = !bb.normal_tex_uri.empty() ? tex_lib.resolve_pack_texture(bb.normal_tex_uri, false)
                                                   : resolve_emb(bb.embedded_normal_idx, false);
        gl::GLuint mt = !bb.mr_tex_uri.empty() ? tex_lib.resolve_pack_texture(bb.mr_tex_uri, false)
                                               : resolve_emb(bb.embedded_mr_idx, false);
        db.base_tex = bt != 0u ? bt : tex_lib.fallback_white();
        db.normal_tex = nt != 0u ? nt : tex_lib.fallback_normal();
        db.mr_tex = mt != 0u ? mt : tex_lib.fallback_white();
        if (!db.is_blend && db.first_index == opaque_index_count_) {
            opaque_index_count_ += db.index_count;
        }
        batches_.push_back(db);
    }

    clips_ = cpu.clips;
    pose_rows_ = cpu.pose_rows;
    bbox_min_ = cpu.bbox_min;
    size_ = cpu.size;
    has_blend_ = cpu.has_blend;
    is_jello_ = cpu.is_jello;
    vram_bytes_ += vbo_bytes + ibo_bytes + sizeof(MaterialBlockUbo) +
                   static_cast<uint64_t>(pose_w) * static_cast<uint64_t>(pose_h) * 16ull;
    return true;
}

void GlModelAsset::destroy() noexcept {
    if (gl::loaded()) {
        for (gl::GLuint t : owned_textures_) {
            if (t != 0u) gl::delete_textures(1, &t);
        }
        if (pose_tex_ != 0u) gl::delete_textures(1, &pose_tex_);
        if (ibo_ != 0u) gl::delete_buffers(1, &ibo_);
        if (vbo_ != 0u) gl::delete_buffers(1, &vbo_);
        if (vao_ != 0u) gl::delete_vertex_arrays(1, &vao_);
    }
    material_ubo_.destroy();
    owned_textures_.clear();
    batches_.clear();
    clips_.clear();
    vao_ = vbo_ = ibo_ = pose_tex_ = 0u;
    pose_rows_ = 0u;
    opaque_index_count_ = 0u;
    has_blend_ = false;
    is_jello_ = false;
    vram_bytes_ = 0u;
}

const BakedClip* GlModelAsset::find_clip(std::string_view lower_name) const noexcept {
    for (const BakedClip& c : clips_) {
        if (c.key_lower == lower_name) return &c;
    }
    return nullptr;
}

}  // namespace ants::app::render3d
