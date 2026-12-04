#include "ants_app/render3d/terrain_3d.hpp"
#include "ants_app/png_decode.hpp"
#include "shaders_3d_world.inc"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ants::app::render3d {

namespace {

inline constexpr int32_t kGroundFirstChdId = 431;
inline constexpr int32_t kGroundLastChdId = 669;
inline constexpr uint8_t kAtlasMud = 8u;
inline constexpr uint8_t kAtlasWater = 45u;
inline constexpr uint8_t kAtlasDirt = 54u;
inline constexpr uint8_t kAtlasSand = 56u;
inline constexpr uint8_t kAtlasSlate = 140u;

gl::GLuint create_rgba_tex_linear(const uint8_t* rgba, int32_t w, int32_t h) {
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2D, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), w, h, 0,
                     gl::kRgba, gl::kUnsignedByte, rgba);
    gl::bind_texture(gl::kTexture2D, 0u);
    return tex;
}

}  // namespace

TerrainRenderer3D::~TerrainRenderer3D() {
    shutdown();
}

bool TerrainRenderer3D::init(const ModelPack& terrain_pack, std::string* error_out) {
    shutdown();
    if (!gl::loaded()) {
        if (error_out != nullptr) *error_out = "GL not loaded";
        return false;
    }

    if (!ground_prog_.compile("terrain_ground", kTileGroundVs, kTileGroundFs, error_out) ||
        !basin_prog_.compile("terrain_basin", kBasinSealVs, kBasinSealFs, error_out) ||
        !stitch_prog_.compile("terrain_mask_stitch", kMaskQuadVs, kMaskStitchFs, error_out) ||
        !blur_prog_.compile("terrain_mask_blur", kMaskQuadVs, kMaskBlurFs, error_out)) {
        shutdown();
        return false;
    }

    const uint8_t* g_ptr = nullptr;
    size_t g_sz = 0u;
    const uint8_t* m_ptr = nullptr;
    size_t m_sz = 0u;
    if (!terrain_pack.read_entry("ground.png", g_ptr, g_sz) ||
        !terrain_pack.read_entry("ground_masks.png", m_ptr, m_sz)) {
        if (error_out != nullptr) *error_out = "terrain_3d.pack missing ground.png or ground_masks.png";
        shutdown();
        return false;
    }

    DecodedImage g_img{}, m_img{};
    if (!decode_png_rgba(g_ptr, g_sz, g_img) || !decode_png_rgba(m_ptr, m_sz, m_img)) {
        if (error_out != nullptr) *error_out = "failed to decode terrain PNG atlases";
        shutdown();
        return false;
    }

    atlas_tex_ = create_rgba_tex_linear(g_img.rgba.data(), g_img.width, g_img.height);
    mask_atlas_tex_ = create_rgba_tex_linear(m_img.rgba.data(), m_img.width, m_img.height);
    if (atlas_tex_ == 0u || mask_atlas_tex_ == 0u) {
        if (error_out != nullptr) *error_out = "failed to upload terrain PNG atlases";
        shutdown();
        return false;
    }

    // Unit quad [0,1]^2 for chunks and basin seal
    static constexpr float kQuadVerts[12] = {
        0.0f, 0.0f,  1.0f, 1.0f,  1.0f, 0.0f,
        0.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f
    };
    gl::gen_vertex_arrays(1, &quad_vao_);
    gl::gen_buffers(1, &quad_vbo_);
    gl::bind_vertex_array(quad_vao_);
    gl::bind_buffer(gl::kArrayBuffer, quad_vbo_);
    gl::buffer_data(gl::kArrayBuffer, sizeof(kQuadVerts), kQuadVerts, gl::kStaticDraw);
    gl::enable_vertex_attrib_array(0);
    gl::vertex_attrib_pointer(0, 2, gl::kFloat, gl::kFalse, 0, nullptr);
    gl::bind_vertex_array(0u);

    gl::gen_vertex_arrays(1, &empty_vao_);

    // Reusable 456x456 scratch buffers for halo-preserving separable Gaussian chunk blur
    constexpr int32_t kScratchSize = kChunkTexSize + 24;  // +1 tile extra margin for blur taps
    gl::gen_framebuffers(1, &mask_fbo_);
    scratch_a_ = create_rgba_tex_linear(nullptr, kScratchSize, kScratchSize);
    scratch_b_ = create_rgba_tex_linear(nullptr, kScratchSize, kScratchSize);

    ground_prog_.use();
    ground_prog_.set_int("u_atlasTex", 0);
    ground_prog_.set_int("u_mapTex", 1);
    ground_prog_.set_int("u_maskArray", 2);
    ground_prog_.set_int("u_shadowMap", 3);
    ground_prog_.set_int("u_fogTex", 4);
    ground_prog_.set_vec2("u_atlasGrid", 16.0f, 15.0f);

    basin_prog_.use();
    basin_prog_.set_int("u_fogTex", 4);

    stitch_prog_.use();
    stitch_prog_.set_int("u_mapTex", 0);
    stitch_prog_.set_int("u_atlasMask", 1);
    stitch_prog_.set_vec2("u_atlasGrid", 16.0f, 15.0f);

    blur_prog_.use();
    blur_prog_.set_int("u_srcTex", 0);
    gl::use_program(0u);

    static_vram_bytes_ =
        static_cast<uint64_t>(g_img.width) * static_cast<uint64_t>(g_img.height) * 4ull +
        static_cast<uint64_t>(m_img.width) * static_cast<uint64_t>(m_img.height) * 4ull +
        static_cast<uint64_t>(kScratchSize) * static_cast<uint64_t>(kScratchSize) * 8ull;
    vram_bytes_ = static_vram_bytes_;
    return true;
}

void TerrainRenderer3D::destroy_map_resources() noexcept {
    if (gl::loaded()) {
        if (map_tex_ != 0u) gl::delete_textures(1, &map_tex_);
        if (fog_tex_ != 0u) gl::delete_textures(1, &fog_tex_);
        if (mask_array_ != 0u) gl::delete_textures(1, &mask_array_);
    }
    map_tex_ = 0u;
    fog_tex_ = 0u;
    mask_array_ = 0u;
    mask_slots_allocated_ = 0;
    lru_.clear();
    visible_chunks_.clear();
    cols_ = 0u;
    rows_ = 0u;
    map_rgba_.clear();
    fog_bytes_.clear();
    map_uploaded_ = false;
    fog_uploaded_ = false;
    vram_bytes_ = static_vram_bytes_;
}

void TerrainRenderer3D::shutdown() noexcept {
    destroy_map_resources();
    if (gl::loaded()) {
        if (scratch_a_ != 0u) gl::delete_textures(1, &scratch_a_);
        if (scratch_b_ != 0u) gl::delete_textures(1, &scratch_b_);
        if (mask_fbo_ != 0u) gl::delete_framebuffers(1, &mask_fbo_);
        if (atlas_tex_ != 0u) gl::delete_textures(1, &atlas_tex_);
        if (mask_atlas_tex_ != 0u) gl::delete_textures(1, &mask_atlas_tex_);
        if (quad_vbo_ != 0u) gl::delete_buffers(1, &quad_vbo_);
        if (quad_vao_ != 0u) gl::delete_vertex_arrays(1, &quad_vao_);
        if (empty_vao_ != 0u) gl::delete_vertex_arrays(1, &empty_vao_);
    }
    scratch_a_ = scratch_b_ = mask_fbo_ = 0u;
    atlas_tex_ = mask_atlas_tex_ = quad_vbo_ = quad_vao_ = empty_vao_ = 0u;
    ground_prog_.destroy();
    basin_prog_.destroy();
    stitch_prog_.destroy();
    blur_prog_.destroy();
    static_vram_bytes_ = 0u;
    vram_bytes_ = 0u;
}

void TerrainRenderer3D::invalidate_map() noexcept {
    map_uploaded_ = false;
    fog_uploaded_ = false;
    for (ChunkSlot& s : lru_) {
        s.cx = -1;
        s.cy = -1;
        s.last_used = 0u;
    }
}

bool TerrainRenderer3D::ensure_mask_cache(uint32_t cols, uint32_t rows) {
    const int32_t chunks_x = std::max<int32_t>(1, (static_cast<int32_t>(cols) + kChunkTiles - 1) / kChunkTiles);
    const int32_t chunks_y = std::max<int32_t>(1, (static_cast<int32_t>(rows) + kChunkTiles - 1) / kChunkTiles);
    const int32_t max_slots = use_glsl_es300() ? kMaxWebSlots : kMaxDesktopSlots;
    const int32_t want_slots = std::clamp(chunks_x * chunks_y, 1, max_slots);
    if (mask_array_ != 0u && mask_slots_allocated_ == want_slots) return true;

    if (mask_array_ != 0u) gl::delete_textures(1, &mask_array_);
    gl::gen_textures(1, &mask_array_);
    if (mask_array_ == 0u) return false;

    gl::bind_texture(gl::kTexture2DArray, mask_array_);
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_3d(gl::kTexture2DArray, 0, static_cast<gl::GLint>(gl::kRgba8),
                     kChunkTexSize, kChunkTexSize, want_slots, 0,
                     gl::kRgba, gl::kUnsignedByte, nullptr);
    gl::bind_texture(gl::kTexture2DArray, 0u);

    mask_slots_allocated_ = want_slots;
    lru_.assign(static_cast<size_t>(want_slots), ChunkSlot{});
    return true;
}

void TerrainRenderer3D::sync_map_and_fog(const ants::sim::Grid& grid,
                                         const ants::sim::WorldState& world,
                                         const std::vector<int32_t>& tile_anim_id,
                                         bool level_set) {
    const uint32_t cols = grid.width();
    const uint32_t rows = grid.height();
    if (cols == 0u || rows == 0u) return;

    const bool resized = (cols != cols_ || rows != rows_);
    if (resized) {
        destroy_map_resources();
        cols_ = cols;
        rows_ = rows;
        ensure_mask_cache(cols, rows);

        gl::gen_textures(1, &map_tex_);
        gl::bind_texture(gl::kTexture2D, map_tex_);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));

        gl::gen_textures(1, &fog_tex_);
        gl::bind_texture(gl::kTexture2D, fog_tex_);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::bind_texture(gl::kTexture2D, 0u);

        vram_bytes_ = static_vram_bytes_ +
                      static_cast<uint64_t>(cols) * static_cast<uint64_t>(rows) * 5ull +
                      static_cast<uint64_t>(mask_slots_allocated_) * static_cast<uint64_t>(kChunkTexSize) *
                      static_cast<uint64_t>(kChunkTexSize) * 4ull;
    }

    const size_t total_cells = static_cast<size_t>(cols) * static_cast<size_t>(rows);
    std::vector<uint8_t> new_map(total_cells * 4u, 255u);
    bool south_water = false;
    bool terrain_changed = !map_uploaded_ || (map_rgba_.size() != new_map.size());

    for (uint32_t r = 0u; r < rows; ++r) {
        for (uint32_t c = 0u; c < cols; ++c) {
            const auto& cell = grid.get_cell(c, r);
            uint8_t atlas_idx = kAtlasDirt;
            if (level_set && cell.terrain_id < tile_anim_id.size()) {
                const int32_t anim_id = tile_anim_id[cell.terrain_id];
                if (anim_id >= kGroundFirstChdId && anim_id <= kGroundLastChdId) {
                    atlas_idx = static_cast<uint8_t>(anim_id - kGroundFirstChdId);
                } else if (cell.terrain_type == ants::sim::TERRAIN_WATER) {
                    atlas_idx = kAtlasWater;
                } else if (cell.is_mud || cell.surface_type == ants::sim::SurfaceType::Mud) {
                    atlas_idx = kAtlasMud;
                } else if (cell.surface_type == ants::sim::SurfaceType::Slate) {
                    atlas_idx = kAtlasSlate;
                } else if (cell.surface_type == ants::sim::SurfaceType::Gravel) {
                    atlas_idx = kAtlasSand;
                }
            } else {
                if (cell.terrain_type == ants::sim::TERRAIN_WATER) atlas_idx = kAtlasWater;
                else if (cell.is_mud || cell.surface_type == ants::sim::SurfaceType::Mud) atlas_idx = kAtlasMud;
                else if (cell.surface_type == ants::sim::SurfaceType::Slate) atlas_idx = kAtlasSlate;
                else if (cell.surface_type == ants::sim::SurfaceType::Gravel) atlas_idx = kAtlasSand;
            }
            if (r + 1u == rows && (atlas_idx == kAtlasWater || cell.terrain_type == ants::sim::TERRAIN_WATER)) {
                south_water = true;
            }
            const bool fire_visible = cell.has_fire() && (!world.fog_of_war_enabled || world.is_tile_revealed(static_cast<int32_t>(c), static_cast<int32_t>(r)));
            const size_t o = (static_cast<size_t>(r) * cols + c) * 4u;
            new_map[o + 0u] = atlas_idx;
            new_map[o + 1u] = fire_visible ? 255u : 0u;
            new_map[o + 2u] = static_cast<uint8_t>((c * 31u + r * 17u) & 0xFFu);
            new_map[o + 3u] = 255u;
            if (!terrain_changed && map_rgba_[o + 0u] != atlas_idx) {
                terrain_changed = true;
            }
        }
    }
    has_south_water_ = south_water;

    const bool any_map_change = !map_uploaded_ || (map_rgba_ != new_map);
    if (any_map_change) {
        map_rgba_ = std::move(new_map);
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, map_tex_);
        gl::pixel_store_i(gl::kUnpackAlignment, 1);
        if (!map_uploaded_) {
            gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8),
                             static_cast<gl::GLsizei>(cols), static_cast<gl::GLsizei>(rows), 0,
                             gl::kRgba, gl::kUnsignedByte, map_rgba_.data());
        } else {
            gl::tex_sub_image_2d(gl::kTexture2D, 0, 0, 0,
                                 static_cast<gl::GLsizei>(cols), static_cast<gl::GLsizei>(rows),
                                 gl::kRgba, gl::kUnsignedByte, map_rgba_.data());
        }
        gl::bind_texture(gl::kTexture2D, 0u);
        map_uploaded_ = true;
        if (terrain_changed) {
            for (ChunkSlot& s : lru_) {
                s.cx = -1;
                s.cy = -1;
                s.last_used = 0u;
            }
        }
    }

    // Sync R8 fogTex (only re-upload when fog state changes)
    std::vector<uint8_t> new_fog(total_cells, 255u);
    if (world.fog_of_war_enabled && !world.fog_revealed.empty()) {
        for (uint32_t r = 0u; r < rows; ++r) {
            for (uint32_t c = 0u; c < cols; ++c) {
                new_fog[static_cast<size_t>(r) * cols + c] =
                    world.is_tile_revealed(static_cast<int32_t>(c), static_cast<int32_t>(r)) ? 255u : 0u;
            }
        }
    }
    if (!fog_uploaded_ || fog_bytes_ != new_fog) {
        fog_bytes_ = std::move(new_fog);
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, fog_tex_);
        gl::pixel_store_i(gl::kUnpackAlignment, 1);
        if (!fog_uploaded_) {
            gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kR8),
                             static_cast<gl::GLsizei>(cols), static_cast<gl::GLsizei>(rows), 0,
                             gl::kRed, gl::kUnsignedByte, fog_bytes_.data());
        } else {
            gl::tex_sub_image_2d(gl::kTexture2D, 0, 0, 0,
                                 static_cast<gl::GLsizei>(cols), static_cast<gl::GLsizei>(rows),
                                 gl::kRed, gl::kUnsignedByte, fog_bytes_.data());
        }
        gl::bind_texture(gl::kTexture2D, 0u);
        fog_uploaded_ = true;
    }
}

void TerrainRenderer3D::bake_chunk_into_slot(int32_t cx, int32_t cy, int32_t slot) {
    constexpr int32_t kScratchSize = kChunkTexSize + 24;
    constexpr float kScratchTiles = static_cast<float>(kScratchSize) / static_cast<float>(kChunkPpt);
    constexpr float kTotalHalo = static_cast<float>(kChunkHalo) + 1.0f;  // 3 tiles around chunk in scratch

    const float origin_x = static_cast<float>(cx * kChunkTiles);
    const float origin_y = static_cast<float>(cy * kChunkTiles);

    gl::bind_framebuffer(gl::kFramebuffer, mask_fbo_);
    gl::disable(gl::kBlend);
    gl::disable(gl::kDepthTest);
    gl::disable(gl::kCullFace);
    gl::disable(gl::kScissorTest);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::bind_vertex_array(empty_vao_);

    // Pass 1: Stitch 64x64 ground_masks tiles over [origin - 3, origin + 35] into scratch_a_
    gl::viewport(0, 0, kScratchSize, kScratchSize);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, scratch_a_, 0);
    stitch_prog_.use();
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, map_tex_);
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2D, mask_atlas_tex_);
    stitch_prog_.set_vec2("u_mapSize", static_cast<float>(cols_), static_cast<float>(rows_));
    stitch_prog_.set_vec2("u_worldMin", origin_x - kTotalHalo, origin_y - kTotalHalo);
    stitch_prog_.set_vec2("u_worldSpan", kScratchTiles, kScratchTiles);
    gl::draw_arrays(gl::kTriangles, 0, 3);

    // Pass 2: Horizontal Gaussian blur scratch_a_ -> scratch_b_
    blur_prog_.use();
    const float inv_s = 1.0f / static_cast<float>(kScratchSize);
    blur_prog_.set_vec2("u_clampMin", 0.5f * inv_s, 0.5f * inv_s);
    blur_prog_.set_vec2("u_clampMax", 1.0f - 0.5f * inv_s, 1.0f - 0.5f * inv_s);
    blur_prog_.set_vec2("u_uvScale", 1.0f, 1.0f);
    blur_prog_.set_vec2("u_uvBias", 0.0f, 0.0f);
    blur_prog_.set_vec2("u_step", inv_s, 0.0f);
    blur_prog_.set_int("u_final", 0);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, scratch_b_, 0);
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, scratch_a_);
    gl::draw_arrays(gl::kTriangles, 0, 3);

    // Pass 3: Vertical Gaussian blur + S-curve from interior of scratch_b_ directly into mask_array_ layer `slot`
    gl::viewport(0, 0, kChunkTexSize, kChunkTexSize);
    gl::framebuffer_texture_layer(gl::kFramebuffer, gl::kColorAttachment0, mask_array_, 0, slot);
    const float crop_scale = static_cast<float>(kChunkTexSize) / static_cast<float>(kScratchSize);
    const float crop_bias = 12.0f * inv_s;  // skip the outer 1-tile (12 px) blur margin
    blur_prog_.set_vec2("u_uvScale", crop_scale, crop_scale);
    blur_prog_.set_vec2("u_uvBias", crop_bias, crop_bias);
    blur_prog_.set_vec2("u_step", 0.0f, inv_s);
    blur_prog_.set_int("u_final", 1);
    gl::bind_texture(gl::kTexture2D, scratch_b_);
    gl::draw_arrays(gl::kTriangles, 0, 3);

    gl::bind_vertex_array(0u);
}

void TerrainRenderer3D::prepare_visible_chunks(float min_tx, float max_tx, float min_tz, float max_tz,
                                               uint64_t frame_id, gl::GLuint restore_fbo) {
    visible_chunks_.clear();
    if (cols_ == 0u || rows_ == 0u || mask_slots_allocated_ <= 0) return;

    const int32_t chunks_x = std::max<int32_t>(1, (static_cast<int32_t>(cols_) + kChunkTiles - 1) / kChunkTiles);
    const int32_t chunks_y = std::max<int32_t>(1, (static_cast<int32_t>(rows_) + kChunkTiles - 1) / kChunkTiles);
    const int32_t cx0 = std::clamp(static_cast<int32_t>(std::floor(min_tx)) / kChunkTiles, 0, chunks_x - 1);
    const int32_t cx1 = std::clamp(static_cast<int32_t>(std::floor(max_tx)) / kChunkTiles, 0, chunks_x - 1);
    const int32_t cy0 = std::clamp(static_cast<int32_t>(std::floor(min_tz)) / kChunkTiles, 0, chunks_y - 1);
    const int32_t cy1 = std::clamp(static_cast<int32_t>(std::floor(max_tz)) / kChunkTiles, 0, chunks_y - 1);

    bool baked_any = false;
    for (int32_t cy = cy0; cy <= cy1; ++cy) {
        for (int32_t cx = cx0; cx <= cx1; ++cx) {
            int32_t found = -1;
            int32_t oldest_slot = 0;
            uint64_t oldest_frame = UINT64_MAX;
            for (int32_t s = 0; s < mask_slots_allocated_; ++s) {
                const ChunkSlot& cs = lru_[static_cast<size_t>(s)];
                if (cs.cx == cx && cs.cy == cy) {
                    found = s;
                    break;
                }
                if (cs.last_used < oldest_frame) {
                    oldest_frame = cs.last_used;
                    oldest_slot = s;
                }
            }
            if (found < 0) {
                found = oldest_slot;
                bake_chunk_into_slot(cx, cy, found);
                lru_[static_cast<size_t>(found)].cx = cx;
                lru_[static_cast<size_t>(found)].cy = cy;
                baked_any = true;
            }
            lru_[static_cast<size_t>(found)].last_used = frame_id;
            visible_chunks_.push_back(VisibleChunk{cx, cy, found});
        }
    }

    if (baked_any) {
        gl::bind_framebuffer(gl::kFramebuffer, restore_fbo);
    }
}

uint32_t TerrainRenderer3D::draw_pass(int pass,
                                      const float view_proj[16],
                                      const float light_view_proj[16],
                                      const float view_dir[3],
                                      const TerrainLighting& lighting,
                                      gl::GLuint shadow_tex,
                                      float shadow_texel,
                                      bool use_shadow,
                                      bool fog_enabled,
                                      float time_sec,
                                      const std::vector<TerrainGlow>& glows,
                                      const std::vector<WaterRipple>& ripples) {
    if (visible_chunks_.empty() || !ground_prog_) return 0u;

    uint32_t draws = 0u;
    const float y_off = (pass == 0) ? 0.0f : (pass == 1 ? -1.35f : 0.004f);

    gl::enable(gl::kDepthTest);
    gl::enable(gl::kCullFace);
    gl::cull_face(gl::kBack);
    gl::front_face(gl::kCcw);
    if (pass == 2) {
        gl::enable(gl::kBlend);
        gl::blend_func_separate(gl::kSrcAlpha, gl::kOneMinusSrcAlpha, gl::kOne, gl::kOneMinusSrcAlpha);
        gl::depth_mask(gl::kFalse);
        gl::depth_func(gl::kLequal);
    } else {
        gl::disable(gl::kBlend);
        gl::depth_mask(gl::kTrue);
        gl::depth_func(gl::kLess);
    }

    ground_prog_.use();
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, atlas_tex_);
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2D, map_tex_);
    gl::active_texture(gl::kTexture2);
    gl::bind_texture(gl::kTexture2DArray, mask_array_);
    gl::active_texture(gl::kTexture3);
    gl::bind_texture(gl::kTexture2D, shadow_tex);
    gl::active_texture(gl::kTexture4);
    gl::bind_texture(gl::kTexture2D, fog_tex_);

    ground_prog_.set_mat4("u_viewProj", view_proj);
    ground_prog_.set_mat4("u_lightViewProj", light_view_proj);
    ground_prog_.set_float("u_yOffset", y_off);
    ground_prog_.set_int("u_waterPass", pass);
    ground_prog_.set_int("u_useShadowMap", use_shadow ? 1 : 0);
    ground_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
    ground_prog_.set_int("u_pbrFloor", 1);
    ground_prog_.set_vec2("u_mapSize", static_cast<float>(cols_), static_cast<float>(rows_));
    ground_prog_.set_float("u_chunkHalo", static_cast<float>(kChunkHalo));
    ground_prog_.set_float("u_chunkSpan", static_cast<float>(kChunkTiles + kChunkHalo * 2));
    ground_prog_.set_float("u_gridAlpha", lighting.grid_alpha);
    ground_prog_.set_float("u_shadowStrength", lighting.shadow_strength);
    ground_prog_.set_float("u_time", time_sec);
    ground_prog_.set_float("u_shadowTexel", shadow_texel);
    ground_prog_.set_vec3("u_viewDir", view_dir);
    ground_prog_.set_vec3("u_keyDir", lighting.key_dir);
    ground_prog_.set_vec3("u_fillDir", lighting.fill_dir);
    ground_prog_.set_vec3("u_keyColor", lighting.key_color);
    ground_prog_.set_vec3("u_fillColor", lighting.fill_color);
    ground_prog_.set_vec3("u_skyColor", lighting.sky_color);
    ground_prog_.set_vec3("u_groundColor", lighting.ground_color);
    ground_prog_.set_vec3("u_gridColor", lighting.grid_color);
    ground_prog_.set_vec4("u_lightMix", lighting.light_mix);

    float glw_data[32] = {};
    float glw_col[24] = {};
    const int glw_count = static_cast<int>(std::min<size_t>(glows.size(), 8u));
    for (int i = 0; i < glw_count; ++i) {
        const TerrainGlow& g = glows[static_cast<size_t>(i)];
        glw_data[i * 4 + 0] = g.x;
        glw_data[i * 4 + 1] = g.z;
        glw_data[i * 4 + 2] = g.radius;
        glw_data[i * 4 + 3] = g.intensity;
        glw_col[i * 3 + 0] = g.r;
        glw_col[i * 3 + 1] = g.g;
        glw_col[i * 3 + 2] = g.b;
    }
    ground_prog_.set_vec4_array("u_glows[0]", 8, glw_data);
    ground_prog_.set_vec3_array("u_glowColors[0]", 8, glw_col);
    ground_prog_.set_int("u_glowCount", glw_count);

    float rip_data[32] = {};
    const int rip_count = static_cast<int>(std::min<size_t>(ripples.size(), 8u));
    for (int i = 0; i < rip_count; ++i) {
        const WaterRipple& r = ripples[static_cast<size_t>(i)];
        rip_data[i * 4 + 0] = r.x;
        rip_data[i * 4 + 1] = r.z;
        rip_data[i * 4 + 2] = r.phase;
        rip_data[i * 4 + 3] = r.radius;
    }
    ground_prog_.set_vec4_array("u_ripples[0]", 8, rip_data);
    ground_prog_.set_int("u_rippleCount", rip_count);

    gl::bind_vertex_array(quad_vao_);
    for (const VisibleChunk& vc : visible_chunks_) {
        const float ox = static_cast<float>(vc.cx * kChunkTiles);
        const float oy = static_cast<float>(vc.cy * kChunkTiles);
        const float sw = std::min<float>(static_cast<float>(kChunkTiles), static_cast<float>(cols_) - ox);
        const float sh = std::min<float>(static_cast<float>(kChunkTiles), static_cast<float>(rows_) - oy);
        if (sw <= 0.0f || sh <= 0.0f) continue;
        ground_prog_.set_vec2("u_chunkOrigin", ox, oy);
        ground_prog_.set_float("u_chunkLayer", static_cast<float>(vc.slot));
        ground_prog_.set_vec2("u_quadOrigin", ox, oy);
        ground_prog_.set_vec2("u_quadSize", sw, sh);
        gl::draw_arrays(gl::kTriangles, 0, 6);
        ++draws;
    }

    // South-edge pond basin seal at Z = rows (prevents oblique 53 deg view from peeking under south-border ponds)
    if (pass == 1 && has_south_water_ && basin_prog_) {
        gl::disable(gl::kCullFace);
        basin_prog_.use();
        basin_prog_.set_mat4("u_viewProj", view_proj);
        basin_prog_.set_vec2("u_mapSize", static_cast<float>(cols_), static_cast<float>(rows_));
        basin_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::draw_arrays(gl::kTriangles, 0, 6);
        ++draws;
    }

    gl::bind_vertex_array(0u);
    if (pass == 2) {
        gl::depth_func(gl::kLess);
        gl::depth_mask(gl::kTrue);
    }
    return draws;
}

}  // namespace ants::app::render3d
