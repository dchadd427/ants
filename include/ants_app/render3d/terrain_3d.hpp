#pragma once

#include "ants_app/render3d/deck_motion.hpp"

// Chunked 32x32 PBR terrain, recessed pond bed with caustics, translucent animated water surface,
// south-edge pond basin seal, RGBA8 mapTex, R8 fogTex shroud, and bounded LRU smoothed mask cache
// (GL_TEXTURE_2D_ARRAY <= 64 slots desktop / <= 32 slots Emscripten, safe for 512x512 & 1024x256 maps).

#include "ants_app/gl_api.hpp"
#include "ants_app/render3d/gl_shader.hpp"
#include "ants_app/render3d/model_pack.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/sim_engine.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ants::app::render3d {

inline constexpr float kHyperWaterY = -0.145f;

struct TerrainLighting {
    float key_dir[3]{-0.6080f, 0.6428f, -0.4660f};
    float fill_dir[3]{0.5514f, 0.4812f, 0.6817f};
    float key_color[3]{3.55f, 3.12f, 2.48f};
    float fill_color[3]{0.28f, 0.42f, 0.68f};
    float sky_color[3]{0.48f, 0.70f, 1.04f};
    float ground_color[3]{0.24f, 0.22f, 0.17f};
    float light_mix[4]{0.92f, 1.00f, 1.06f, 0.0f};
    float grid_color[3]{0.05f, 0.07f, 0.06f};
    float shadow_strength{0.76f};
    float shadow_softness{1.0f};
    float grid_alpha{0.0f};
    float storm_params[4]{0.0f, 0.0f, 0.0f, 0.0f};  // (wetness, lightningFlash, timeSec, rippleStrength); 0 for non-Storm
    float snow_params[4]{0.0f, 0.0f, 0.0f, 0.0f};   // (snowCover, windGust, timeSec, gameplayActive); 0 for non-Snow
};

struct TerrainGlow {
    float x{0.0f}, z{0.0f}, radius{2.2f}, intensity{0.9f};
    float r{1.85f}, g{0.68f}, b{0.16f};
};

struct WaterRipple {
    float x{0.0f}, z{0.0f}, phase{0.0f}, radius{0.78f};
};

struct TerrainFlyoverParams {
    bool active{false};
    float camera_pos[3]{0.0f, 10.0f, 0.0f};
    float fog_color[3]{0.80f, 0.84f, 0.80f};
    float fog_start{18.0f};
    float fog_end{48.0f};
    float edge_fade_tiles{5.5f};
};

class TerrainRenderer3D {
public:
    static constexpr int32_t kChunkTiles = 32;
    static constexpr int32_t kChunkHalo = 2;
    static constexpr int32_t kChunkPpt = 24;  // 24 px/tile -> (32+4)*24 = 864x864 per array layer (2x sharp biome contours)
    static constexpr int32_t kChunkTexSize = (kChunkTiles + kChunkHalo * 2) * kChunkPpt;  // 864
    static constexpr int32_t kMaxDesktopSlots = 26;  // 26 x 864x864x4 = 74.0 MiB; covers <= 26 chunks at 4K zoom-out + pan buffer within 256 MiB VRAM budget (incl. 4096 shadow map)
    static constexpr int32_t kMaxWebSlots = 20;  // 20 x (864^2*4 + 512^2*4*4/3) = 83.6 MiB; leaves room for WebGL2 MSAA FBO within 256 MiB budget
    static constexpr int32_t kPrebakeMaxChunks = 16;
    static constexpr float kChunkCullMarginX = 2.0f;
    static constexpr float kChunkCullMarginNorth = 2.0f;
    static constexpr float kChunkCullMarginSouth = 3.0f;

    struct ChunkRange { int32_t cx0, cx1, cy0, cy1; };  // Inclusive
    static ChunkRange visible_chunk_bounds(float min_tx, float max_tx, float min_tz, float max_tz,
                                           int32_t chunks_x, int32_t chunks_y) noexcept;

    // Prefetch budget only. A camera cut may need more visible chunks immediately.
    static constexpr int32_t kMaxChunkBakesPerFrame = 2;
    static constexpr int32_t kDetailLutSize = 256;
    static constexpr int32_t kDetailLutLayers = 3;
    static constexpr int32_t kBakedLandTexSize = 512;  // WebGL2-only pre-baked chunk land albedo+roughness (512x512x20 RGBA8 + mipmaps = 26.67 MiB)

    static constexpr uint64_t web_baked_land_vram_bytes(int32_t slots) noexcept {
        if (slots <= 0) return 0ull;
        const uint64_t base = static_cast<uint64_t>(slots) * static_cast<uint64_t>(kBakedLandTexSize) *
                              static_cast<uint64_t>(kBakedLandTexSize) * 4ull;
        return (base * 4ull) / 3ull;  // Full mipmap chain (GL_LINEAR_MIPMAP_LINEAR) adds +1/3 VRAM
    }

    /// Deterministically bakes a periodic 256x256x3 RGBA8 procedural detail LUT (Gravel, Slate, Water/Caustics).
    static std::vector<uint8_t> build_detail_lut_256x3();

    TerrainRenderer3D() = default;
    ~TerrainRenderer3D();

    TerrainRenderer3D(const TerrainRenderer3D&) = delete;
    TerrainRenderer3D& operator=(const TerrainRenderer3D&) = delete;

    bool init(const ModelPack& terrain_pack, std::string* error_out = nullptr);
    void shutdown() noexcept;

    void invalidate_map() noexcept;

    /// Uploads or refreshes `RGBA8` mapTex (including live fire-wall scorch flags) and `R8` fogTex.
    void sync_map_and_fog(const ants::sim::Grid& grid,
                          const ants::sim::WorldState& world,
                          const std::vector<int32_t>& tile_anim_id,
                          bool level_set,
                          uint8_t hud_team_id = 0u);

    /// Ensures all chunks intersecting `[min_tx..max_tx] x [min_tz..max_tz]` are baked in the LRU array.
    void prepare_visible_chunks(float min_tx, float max_tx, float min_tz, float max_tz,
                                uint64_t frame_id, gl::GLuint restore_fbo, bool hyperrealism = false);

    /// Pass 0 (opaque land Y=0), Pass 1 (recessed pond bed Y=-1.35 + south basin seal),
    /// or Pass 2 (translucent water surface Y=+0.004 with swimmer ripples).
    uint32_t draw_pass(int pass,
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
                       const std::vector<WaterRipple>& ripples,
                       const TerrainFlyoverParams* flyover = nullptr,
                       int quality = 2,
                       gl::GLuint shadow_dyn_tex = 0u,
                       float shadow_dyn_texel = 1.0f / 1024.0f,
                       bool use_shadow_dyn = false,
                       bool hyperrealism = false,
                       bool has_photo_tex = false,
                       bool has_hdri = false);

    gl::GLuint fog_tex() const noexcept { return fog_tex_; }
    gl::GLuint elev_tex() const noexcept { return elev_tex_; }
    gl::GLuint noise_tex() const noexcept { return noise_tex_; }
    const sim::MovingPlatform* on_deck(float x, float z) const noexcept {
        if (canyon_) for (const auto& p : decks_) {
            if (p.contains(static_cast<int>(x), static_cast<int>(z)))
                return &p;
        }
        return nullptr;
    }
    const std::array<float, 3>& deck_positions() const noexcept { return motion_.x; }
    void update_decks(float now) noexcept { if (canyon_) motion_.update(decks_, now); else motion_ = {}; }
    float deck_offset(float x, float z) const noexcept {
        const auto* p = on_deck(x, z);
        return p ? motion_.offset(*p, static_cast<size_t>(p - decks_.data())) : 0.0f;
    }
    bool has_sim_elevation() const noexcept { return has_sim_elevation_; }
    bool hyperrealism_active() const noexcept { return hyperrealism_active_; }
    /// Exact deterministic 3D terrain heightfield matching kTileGroundVs (Hyperrealism micro-relief + simulation rolling hills).
    float sample_hyper_height(float wx, float wz) const noexcept;
    /// Exact deterministic bilinear height of simulation rolling hills (0.0 when map has no elevation grid).
    float sample_sim_elevation(float wx, float wz) const noexcept;
    /// Central-difference world-space terrain slope gradient (dh/dx, dh/dz) for natural ant body tilt on slopes.
    void sample_slope_gradient(float wx, float wz, float& dh_dx, float& dh_dz) const noexcept;
    const std::vector<uint8_t>& fog_bytes() const noexcept { return fog_bytes_; }
    uint32_t map_cols() const noexcept { return cols_; }
    uint32_t map_rows() const noexcept { return rows_; }
    uint32_t visible_chunk_count() const noexcept { return static_cast<uint32_t>(visible_chunks_.size()); }
    int32_t mask_slots_allocated() const noexcept { return mask_slots_allocated_; }
    uint32_t last_chunks_baked() const noexcept { return last_chunks_baked_; }
    uint64_t approx_vram_bytes() const noexcept {
#if !defined(__EMSCRIPTEN__)
        if (height_array_ != 0u) return vram_bytes_ + 131u * 131u * 16u * static_cast<uint64_t>(mask_slots_allocated_);
#endif
        return vram_bytes_;
    }
#if !defined(__EMSCRIPTEN__)
    uint64_t height_revision() const noexcept { return height_revision_; }
#endif
    static const char* ground_fs_source() noexcept;
    static const char* pond_bank_fs_source() noexcept;
    static const char* land_bake_fs_source() noexcept;
    static const char* land_mip_fs_source() noexcept;
    static const char* mask_quad_vs_source() noexcept;

private:
    struct ChunkSlot {
        int32_t cx{-1};
        int32_t cy{-1};
        uint64_t last_used{0};
    };

    struct VisibleChunk {
        int32_t cx{0};
        int32_t cy{0};
        int32_t slot{0};
    };

    struct ChunkInstance {
        float ox{0.0f};
        float oy{0.0f};
        float sw{0.0f};
        float sh{0.0f};
        float layer{0.0f};
        float mx{0.0f};
        float my{0.0f};
    };

    struct WaterSpan {
        float ox{0.0f};
        float oy{0.0f};
        float sw{0.0f};
        float sh{0.0f};
    };

    bool ensure_mask_cache(uint32_t cols, uint32_t rows);
    void bake_chunk_into_slot(int32_t cx, int32_t cy, int32_t slot);
#if defined(__EMSCRIPTEN__)
    void generate_baked_land_layer_mips(int32_t slot);
#endif
    void rebuild_pond_banks(const ants::sim::Grid& grid);
    void sync_sim_elevation(const ants::sim::Grid& grid);
    void destroy_pond_banks() noexcept;
    void destroy_map_resources() noexcept;

    GlShaderProgram land_prog_;
    GlShaderProgram bed_prog_;
    GlShaderProgram water_prog_;
    GlShaderProgram bank_prog_;
    GlShaderProgram basin_prog_;
    GlShaderProgram stitch_prog_;
    GlShaderProgram blur_prog_;
#if !defined(__EMSCRIPTEN__)
    bool prepare_hyper_heights();
    GlShaderProgram hyper_land_prog_;
    GlShaderProgram height_prog_;
    gl::GLuint height_array_{0};
    std::vector<std::vector<float>> heights_;
    std::vector<bool> height_ready_;
    uint64_t height_revision_{0};
    // Asynchronous chunk-height readback (PBO + fence): the bake never stalls the GPU pipeline.
    struct HeightReadback {
        gl::GLuint pbo{0};
        void* sync{nullptr};
        size_t heights_idx{0};
        uint32_t epoch{0};
    };
    std::vector<HeightReadback> height_readbacks_;
    uint32_t height_epoch_{0};
    void poll_hyper_height_readbacks();
    void drop_hyper_height_readbacks() noexcept;
#endif
#if defined(__EMSCRIPTEN__)
    GlShaderProgram land_prog_full_;
    GlShaderProgram land_bake_prog_;
    GlShaderProgram land_mip_prog_;
#endif

    gl::GLuint quad_vao_{0};
    gl::GLuint quad_vbo_{0};
    gl::GLuint hyper_grid_vao_{0};
    gl::GLuint water_grid_vao_{0};
    gl::GLuint hyper_grid_vbo_{0};
    gl::GLuint hyper_grid_ibo_{0};
    uint32_t hyper_grid_index_count_{0};
    gl::GLuint chunk_inst_vbo_{0};
    size_t chunk_inst_vbo_cap_{0u};
    gl::GLuint water_quad_vao_{0};
    gl::GLuint water_chunk_inst_vbo_{0};
    size_t water_chunk_inst_vbo_cap_{0u};
    gl::GLuint empty_vao_{0};
    gl::GLuint bank_vao_{0};
    gl::GLuint bank_vbo_{0};
    gl::GLuint bank_ibo_{0};
    uint32_t bank_index_count_{0};
    uint64_t bank_vram_bytes_{0};
    gl::GLuint atlas_tex_{0};
    gl::GLuint mask_atlas_tex_{0};
    gl::GLuint noise_tex_{0};
    gl::GLuint detail_lut_tex_{0};
    gl::GLuint map_tex_{0};
    gl::GLuint fog_tex_{0};
    gl::GLuint elev_tex_{0};

    gl::GLuint mask_fbo_{0};
    gl::GLuint scratch_a_{0};
    gl::GLuint scratch_b_{0};
    gl::GLuint mask_array_{0};
#if defined(__EMSCRIPTEN__)
    gl::GLuint baked_land_array_{0};
#endif
    int32_t mask_slots_allocated_{0};
    std::vector<ChunkSlot> lru_;
    std::vector<VisibleChunk> visible_chunks_;
    std::vector<ChunkInstance> chunk_instances_;
    std::vector<ChunkInstance> water_chunk_instances_;
    std::vector<std::vector<WaterSpan>> chunk_water_spans_;
    int32_t chunks_x_{0};
    int32_t chunks_y_{0};

    uint32_t cols_{0};
    uint32_t rows_{0};
    bool has_south_water_{false};
    std::vector<uint8_t> map_rgba_;
    std::vector<uint8_t> scratch_map_rgba_;
    std::vector<uint32_t> cached_cell_sig_;
    bool cached_any_fire_{false};
    std::vector<uint8_t> fog_bytes_;
    std::vector<uint8_t> scratch_fog_bytes_;
    std::vector<uint8_t> fog_raw_cache_;
    bool fog_all_revealed_{false};
    bool map_uploaded_{false};
    bool fog_uploaded_{false};
    bool elev_uploaded_{false};
    bool canyon_{false};
    bool volcano_{false};   // VOLCANO.LVL (#418): canyon geometry with basalt terraces
    std::array<sim::MovingPlatform, 3> decks_{};
    DeckMotion motion_{};
    bool has_sim_elevation_{false};
    bool hyperrealism_active_{false};
    uint64_t sim_elev_sig_{0u};
    std::vector<float> sim_elev_tiles_;
    std::vector<uint8_t> elev_rgba_;
    bool prebake_pending_{false};
    uint32_t last_chunks_baked_{0u};
    uint32_t last_sync_match_ms_{UINT32_MAX};
    bool last_sync_fog_{false};
    bool last_sync_fog_tactical_{false};
    bool last_sync_level_set_{false};
    uint8_t last_sync_hud_team_{255u};
    std::array<uint8_t, ants::sim::MAX_PLAYERS> last_sync_alliances_{};
    std::array<uint8_t, ants::sim::MAX_PLAYERS> last_sync_alliance_masks_{};
    uintptr_t last_sync_grid_data_{0u};
    uintptr_t last_sync_tile_anim_data_{0u};
    size_t last_sync_tile_anim_size_{0u};
    uintptr_t last_sync_fog_data_{0u};
    size_t last_sync_fog_size_{0u};
    uint64_t vram_bytes_{0};
    uint64_t static_vram_bytes_{0};
};

}  // namespace ants::app::render3d
