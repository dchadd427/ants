#include "ants_sim/canyon_rim.hpp"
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

inline uint32_t pack_terrain_cell_sig(const ants::sim::TileCell& cell) noexcept {
    const uint32_t fire_tag = cell.has_fire()
        ? 1u + (cell.interactive_owner < 4u ? static_cast<uint32_t>(cell.interactive_owner) : 4u)
        : 0u;
    return static_cast<uint32_t>(cell.terrain_id) |
           (static_cast<uint32_t>(cell.terrain_type) << 16u) |
           (cell.is_mud ? (1u << 24u) : 0u) |
           ((static_cast<uint32_t>(cell.surface_type) & 0x0Fu) << 25u) |
           (fire_tag << 29u);
}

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

gl::GLuint create_noise_lut_256() {
    constexpr int32_t kN = 256;
    std::vector<uint8_t> px(static_cast<size_t>(kN) * static_cast<size_t>(kN) * 4u);
    auto hash_u8 = [](uint32_t x, uint32_t y, uint32_t seed) noexcept -> uint8_t {
        uint32_t h = x * 374761393u + y * 668265263u + seed * 1442695041u;
        h = (h ^ (h >> 13u)) * 1274126177u;
        h ^= (h >> 16u);
        return static_cast<uint8_t>(h & 0xFFu);
    };
    for (int32_t y = 0; y < kN; ++y) {
        const uint32_t uy = static_cast<uint32_t>(y);
        for (int32_t x = 0; x < kN; ++x) {
            const uint32_t ux = static_cast<uint32_t>(x);
            const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(kN) + static_cast<size_t>(x)) * 4u;
            px[o + 0u] = hash_u8(ux, uy, 1u);
            px[o + 1u] = hash_u8((ux + 37u) & 255u, (uy + 17u) & 255u, 1u);
            px[o + 2u] = hash_u8((ux + 91u) & 255u, (uy + 113u) & 255u, 3u);
            px[o + 3u] = hash_u8((ux + 173u) & 255u, (uy + 53u) & 255u, 4u);
        }
    }
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2D, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), kN, kN, 0,
                     gl::kRgba, gl::kUnsignedByte, px.data());
    gl::bind_texture(gl::kTexture2D, 0u);
    return tex;
}

inline int32_t lut_pos_mod(int32_t v, int32_t p) noexcept {
    const int32_t r = v % p;
    return r < 0 ? r + p : r;
}

inline float lut_hash01(int32_t x, int32_t y, uint32_t seed) noexcept {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u +
                 static_cast<uint32_t>(y) * 668265263u +
                 seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline float lut_smoothstep(float e0, float e1, float x) noexcept {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float lut_pnoise_d(float u, float v, int32_t px, int32_t py, uint32_t seed,
                          float& gx_out, float& gy_out) noexcept {
    const float qx = (u - std::floor(u)) * static_cast<float>(px);
    const float qy = (v - std::floor(v)) * static_cast<float>(py);
    const int32_t ix = static_cast<int32_t>(std::floor(qx));
    const int32_t iy = static_cast<int32_t>(std::floor(qy));
    const float fx = qx - static_cast<float>(ix);
    const float fy = qy - static_cast<float>(iy);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float dux = 6.0f * fx * (1.0f - fx);
    const float duy = 6.0f * fy * (1.0f - fy);
    const int32_t x0 = lut_pos_mod(ix, px), x1 = lut_pos_mod(ix + 1, px);
    const int32_t y0 = lut_pos_mod(iy, py), y1 = lut_pos_mod(iy + 1, py);
    const float a = lut_hash01(x0, y0, seed);
    const float b = lut_hash01(x1, y0, seed);
    const float c = lut_hash01(x0, y1, seed);
    const float d = lut_hash01(x1, y1, seed);
    const float k1 = b - a, k2 = c - a, k3 = a - b - c + d;
    gx_out = dux * (k1 + k3 * uy);
    gy_out = duy * (k2 + k3 * ux);
    return a + k1 * ux + k2 * uy + k3 * ux * uy;
}

inline float lut_pnoise(float u, float v, int32_t px, int32_t py, uint32_t seed) noexcept {
    float gx = 0.0f, gy = 0.0f;
    return lut_pnoise_d(u, v, px, py, seed, gx, gy);
}

inline uint8_t lut_u8(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

gl::GLuint create_detail_lut() {
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2DArray, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
#if !defined(__EMSCRIPTEN__) && !defined(__APPLE__)
    // Cache the desktop soilHash lattice, including a margin for warped UVs.
    // One hardware bilinear sample replaces four hash evaluations per octave.
    constexpr int32_t kN = 2048;
    std::vector<float> px(static_cast<size_t>(kN) * kN);
    const auto fract = [](float v) { return v - std::floor(v); };
    for (int32_t y = 0; y < kN; ++y) {
        const float b = fract(static_cast<float>(y - 64) * 0.1030f);
        for (int32_t x = 0; x < kN; ++x) {
            const float a = fract(static_cast<float>(x - 64) * 0.1031f);
            const float h = a * (b + 33.33f) + b * (a + 33.33f);
            px[static_cast<size_t>(y) * kN + static_cast<size_t>(x)] = fract(((a + h) + (b + h)) * (a + h));
        }
    }
    constexpr gl::GLint kR16F = 0x822D;
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_image_3d(gl::kTexture2DArray, 0, kR16F, kN, kN, 1, 0, gl::kRed, gl::kFloat, px.data());
#else
    const std::vector<uint8_t> data = TerrainRenderer3D::build_detail_lut_256x3();
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinearMipmapLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kRepeat));
    gl::apply_anisotropy(gl::kTexture2DArray, 4.0f);
    gl::tex_image_3d(gl::kTexture2DArray, 0, static_cast<gl::GLint>(gl::kRgba8),
                     TerrainRenderer3D::kDetailLutSize, TerrainRenderer3D::kDetailLutSize,
                     TerrainRenderer3D::kDetailLutLayers, 0,
                     gl::kRgba, gl::kUnsignedByte, data.data());
    gl::generate_mipmap(gl::kTexture2DArray);
#endif
    gl::bind_texture(gl::kTexture2DArray, 0u);
    return tex;
}

}  // namespace

std::vector<uint8_t> TerrainRenderer3D::build_detail_lut_256x3() {
    constexpr int32_t kN = kDetailLutSize;
    constexpr size_t kLayerBytes = static_cast<size_t>(kN) * static_cast<size_t>(kN) * 4u;
    std::vector<uint8_t> out(kLayerBytes * static_cast<size_t>(kDetailLutLayers), 0u);
    constexpr float kInvN = 1.0f / static_cast<float>(kN);

    auto eval_gravel = [](float u, float v, int32_t period, float density, uint32_t seed,
                          float& mask_o, float& dome_o, float& rim_o, float& tint_o) noexcept {
        const float qx = u * static_cast<float>(period);
        const float qy = v * static_cast<float>(period);
        const int32_t ix = static_cast<int32_t>(std::floor(qx));
        const int32_t iy = static_cast<int32_t>(std::floor(qy));
        const float fx = qx - static_cast<float>(ix);
        const float fy = qy - static_cast<float>(iy);
        float best_norm2 = 64.0f;
        float best_tint = 0.5f;
        for (int32_t dj = -1; dj <= 1; ++dj) {
            const int32_t cy = lut_pos_mod(iy + dj, period);
            for (int32_t di = -1; di <= 1; ++di) {
                const int32_t cx = lut_pos_mod(ix + di, period);
                const float hx = lut_hash01(cx, cy, seed);
                const float hy = lut_hash01(cx, cy, seed + 1u);
                const float present = lut_hash01(cx, cy, seed + 2u);
                if (present < (1.0f - density)) continue;
                const float dvx = fx - (static_cast<float>(di) + 0.5f + (hx - 0.5f) * 0.52f);
                const float dvy = fy - (static_cast<float>(dj) + 0.5f + (hy - 0.5f) * 0.52f);
                const float avx = (hx - 0.5f) * 1.7f + 0.01f;
                const float avy = (hy - 0.5f) * 1.3f + 0.02f;
                const float inv_len = 1.0f / std::sqrt(avx * avx + avy * avy);
                const float ax = avx * inv_len, ay = avy * inv_len;
                const float rx = dvx * ax + dvy * ay;
                const float ry = (-dvx * ay + dvy * ax) * (1.0f + 0.50f * present);
                const float rad = 0.16f + 0.21f * hy;
                const float norm2 = (rx * rx + ry * ry) / (rad * rad);
                if (norm2 < best_norm2) {
                    best_norm2 = norm2;
                    best_tint = lut_hash01(cx, cy, seed + 3u);
                }
            }
        }
        const float best_norm = std::sqrt(best_norm2);
        mask_o = lut_smoothstep(1.05f, 0.68f, best_norm);
        dome_o = std::sqrt(std::max(0.0f, 1.0f - std::min(best_norm2, 1.0f))) * mask_o;
        rim_o = lut_smoothstep(0.74f, 1.04f, best_norm) * (1.0f - lut_smoothstep(1.04f, 1.46f, best_norm));
        tint_o = best_tint;
    };

    for (int32_t y = 0; y < kN; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) * kInvN;
        for (int32_t x = 0; x < kN; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * kInvN;
            const size_t pix = (static_cast<size_t>(y) * static_cast<size_t>(kN) + static_cast<size_t>(x)) * 4u;

            // Layer 0: Periodic 2-layer Gravel (mask, domeH, rimAo, continuousMineralTint)
            float cm = 0.0f, cd = 0.0f, cr = 0.0f, ct = 0.5f;
            float fm = 0.0f, fd = 0.0f, fr = 0.0f, ft = 0.5f;
            eval_gravel(u, v, 10, 0.72f, 11u, cm, cd, cr, ct);
            eval_gravel(u, v, 20, 0.78f, 23u, fm, fd, fr, ft);
            const float g_mask = std::clamp(std::max(cm, fm * 0.62f), 0.0f, 1.0f);
            const float g_dome = std::clamp(cd * 0.78f + fd * 0.34f, 0.0f, 1.0f);
            const float g_rim = std::clamp(cr + fr * 0.55f, 0.0f, 1.0f);
            const float w_sum = cm + fm * 0.62f;
            const float g_tint = (w_sum > 1e-4f) ? ((ct * cm + ft * fm * 0.62f) / w_sum) : ct;
            out[pix + 0u] = lut_u8(g_mask);
            out[pix + 1u] = lut_u8(g_dome);
            out[pix + 2u] = lut_u8(g_rim);
            out[pix + 3u] = lut_u8(g_tint);

            // Layer 1: Periodic Slate Flagstone (joint, slabTint, bevelStrataH, crack)
            const float wu = u + (lut_pnoise(u, v, 12, 12, 31u) - 0.5f) * (0.16f / 6.0f);
            const float wv = v + (lut_pnoise(u, v, 12, 12, 37u) - 0.5f) * (0.16f / 6.0f);
            const float sqx = (wu - std::floor(wu)) * 6.0f;
            const float sqy = (wv - std::floor(wv)) * 6.0f;
            const int32_t six = static_cast<int32_t>(std::floor(sqx));
            const int32_t siy = static_cast<int32_t>(std::floor(sqy));
            const float sfx = sqx - static_cast<float>(six);
            const float sfy = sqy - static_cast<float>(siy);
            float sd1 = 8.0f, sd2 = 8.0f, slab_tint = 0.5f;
            for (int32_t dj = -1; dj <= 1; ++dj) {
                const int32_t cy = lut_pos_mod(siy + dj, 6);
                for (int32_t di = -1; di <= 1; ++di) {
                    const int32_t cx = lut_pos_mod(six + di, 6);
                    const float hx = lut_hash01(cx, cy, 41u);
                    const float hy = lut_hash01(cx, cy, 43u);
                    const float ox = static_cast<float>(di) + 0.16f + 0.68f * hx - sfx;
                    const float oy = static_cast<float>(dj) + 0.16f + 0.68f * hy - sfy;
                    const float d = ox * ox + oy * oy;
                    if (d < sd1) { sd2 = sd1; sd1 = d; slab_tint = lut_hash01(cx, cy, 47u); }
                    else if (d < sd2) { sd2 = d; }
                }
            }
            const float sedge = std::sqrt(sd2) - std::sqrt(sd1);
            const float s_joint = 1.0f - lut_smoothstep(0.012f, 0.044f, sedge);
            const float s_bevel = lut_smoothstep(0.012f, 0.092f, sedge);
            const float strata = lut_pnoise(u * 2.0f + v, -u + v * 2.0f, 4, 12, 51u);
            const float cu = u + (lut_pnoise(u, v, 6, 6, 53u) - 0.5f) * 0.08f;
            const float cv = v + (lut_pnoise(u, v, 6, 6, 59u) - 0.5f) * 0.08f;
            const float cn = lut_pnoise(cu, cv, 18, 18, 61u);
            const float s_crack = std::pow(std::clamp(1.0f - std::abs(2.0f * cn - 1.0f), 0.0f, 1.0f), 7.5f);
            const size_t p1 = kLayerBytes + pix;
            out[p1 + 0u] = lut_u8(s_joint);
            out[p1 + 1u] = lut_u8(slab_tint);
            out[p1 + 2u] = lut_u8(s_bevel * 0.72f + strata * 0.28f);
            out[p1 + 3u] = lut_u8(s_crack);

            // Layer 2: Periodic Water Wave + Caustics (waveH, dH/dx, dH/dz, causticsEdge)
            float gx1 = 0.0f, gy1 = 0.0f, rx2 = 0.0f, ry2 = 0.0f;
            const float wh1 = lut_pnoise_d(u, v, 6, 10, 71u, gx1, gy1);
            const float wh2 = lut_pnoise_d(u + v, -u + v, 8, 14, 73u, rx2, ry2);
            const float w_h = std::clamp(wh1 * 0.62f + wh2 * 0.38f, 0.0f, 1.0f);
            const float w_gx = gx1 * 0.62f + (rx2 - ry2) * 0.28f;
            const float w_gy = gy1 * 0.62f + (rx2 + ry2) * 0.28f;
            const float cwu = u + (lut_pnoise(u, v, 4, 4, 79u) - 0.5f) * 0.045f;
            const float cwv = v + (lut_pnoise(u, v, 4, 4, 83u) - 0.5f) * 0.045f;
            const float cqx = (cwu - std::floor(cwu)) * 8.0f;
            const float cqy = (cwv - std::floor(cwv)) * 8.0f;
            const int32_t cix = static_cast<int32_t>(std::floor(cqx));
            const int32_t ciy = static_cast<int32_t>(std::floor(cqy));
            const float cfx = cqx - static_cast<float>(cix);
            const float cfy = cqy - static_cast<float>(ciy);
            float cd1 = 8.0f, cd2 = 8.0f;
            for (int32_t dj = -1; dj <= 1; ++dj) {
                const int32_t cy = lut_pos_mod(ciy + dj, 8);
                for (int32_t di = -1; di <= 1; ++di) {
                    const int32_t cx = lut_pos_mod(cix + di, 8);
                    const float hx = lut_hash01(cx, cy, 89u);
                    const float hy = lut_hash01(cx, cy, 97u);
                    const float ox = static_cast<float>(di) + 0.15f + 0.70f * hx - cfx;
                    const float oy = static_cast<float>(dj) + 0.15f + 0.70f * hy - cfy;
                    const float d = ox * ox + oy * oy;
                    if (d < cd1) { cd2 = cd1; cd1 = d; }
                    else if (d < cd2) { cd2 = d; }
                }
            }
            const float cedge = std::sqrt(cd2) - std::sqrt(cd1);
            const float caust = std::pow(std::clamp(1.0f - lut_smoothstep(0.0f, 0.24f, cedge), 0.0f, 1.0f), 2.2f);
            const size_t p2 = kLayerBytes * 2u + pix;
            out[p2 + 0u] = lut_u8(w_h);
            out[p2 + 1u] = lut_u8(0.5f + w_gx * 0.38f);
            out[p2 + 2u] = lut_u8(0.5f + w_gy * 0.38f);
            out[p2 + 3u] = lut_u8(caust);
        }
    }
    return out;
}

TerrainRenderer3D::~TerrainRenderer3D() {
    shutdown();
}

bool TerrainRenderer3D::init(const ModelPack& terrain_pack, std::string* error_out) {
    shutdown();
    if (!gl::loaded()) {
        if (error_out != nullptr) *error_out = "GL not loaded";
        return false;
    }

    const char* const ground_fs = ground_fs_source();
    if (!land_prog_.compile("terrain_land", kTileGroundVs, ground_fs, error_out, "#define TERRAIN_PASS_LAND 1") ||
        !bed_prog_.compile("terrain_bed", kTileGroundVs, ground_fs, error_out, "#define TERRAIN_PASS_BED 1") ||
        !water_prog_.compile("terrain_water", kTileGroundVs, ground_fs, error_out, "#define TERRAIN_PASS_WATER 1") ||
        !bank_prog_.compile("terrain_pond_banks", kPondBankVs, pondBankFs(), error_out) ||
        !basin_prog_.compile("terrain_basin", kBasinSealVs, kBasinSealFs, error_out) ||
        !stitch_prog_.compile("terrain_mask_stitch", kMaskQuadVs, kMaskStitchFs, error_out) ||
        !blur_prog_.compile("terrain_mask_blur", kMaskQuadVs, kMaskBlurFs, error_out)
#if !defined(__EMSCRIPTEN__)
        || !hyper_land_prog_.compile("terrain_land_hyper", kTileGroundVs, ground_fs, error_out,
                                     "#define TERRAIN_PASS_LAND 1\n#define TERRAIN_HYPER_NODISCARD 1\n#define TERRAIN_HYPER_PHOTO_FAST 1")
        || !height_prog_.compile("terrain_height", kMaskQuadVs, kHyperHeightFs, error_out)
#endif
#if defined(__EMSCRIPTEN__)
        || !land_prog_full_.compile("terrain_land_full", kTileGroundVs, ground_fs, error_out, "#define TERRAIN_PASS_LAND 1\n#define TERRAIN_LAND_FULL 1")
        || !land_bake_prog_.compile("terrain_land_bake", kMaskQuadVs, landBakeFs(), error_out)
        || !land_mip_prog_.compile("terrain_land_mip", kMaskQuadVs, land_mip_fs_source(), error_out)
#endif
    ) {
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
    noise_tex_ = create_noise_lut_256();
    detail_lut_tex_ = create_detail_lut();
    if (atlas_tex_ == 0u || mask_atlas_tex_ == 0u || noise_tex_ == 0u || detail_lut_tex_ == 0u) {
        if (error_out != nullptr) *error_out = "failed to upload terrain PNG atlases";
        shutdown();
        return false;
    }
    gl::bind_texture(gl::kTexture2D, atlas_tex_);
    gl::apply_anisotropy(gl::kTexture2D, 8.0f);
    gl::bind_texture(gl::kTexture2D, 0u);

    // Unit quad [0,1]^2 + instanced chunk buffer (locations 1 & 2, divisor 1)
    static constexpr float kQuadVerts[12] = {
        0.0f, 0.0f,  1.0f, 1.0f,  1.0f, 0.0f,
        0.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f
    };
    gl::gen_vertex_arrays(1, &quad_vao_);
    gl::gen_buffers(1, &quad_vbo_);
    gl::gen_buffers(1, &chunk_inst_vbo_);
    gl::gen_vertex_arrays(1, &water_quad_vao_);
    gl::gen_buffers(1, &water_chunk_inst_vbo_);
    gl::bind_buffer(gl::kArrayBuffer, quad_vbo_);
    gl::buffer_data(gl::kArrayBuffer, sizeof(kQuadVerts), kQuadVerts, gl::kStaticDraw);

    auto setup_chunk_vao = [&](gl::GLuint vao, gl::GLuint inst_vbo, gl::GLuint vertices) {
        gl::bind_vertex_array(vao);
        gl::bind_buffer(gl::kArrayBuffer, vertices);
        gl::enable_vertex_attrib_array(0);
        gl::vertex_attrib_pointer(0, 2, gl::kFloat, gl::kFalse, 0, nullptr);
        gl::bind_buffer(gl::kArrayBuffer, inst_vbo);
        const gl::GLsizei cstride = static_cast<gl::GLsizei>(sizeof(ChunkInstance));
        gl::enable_vertex_attrib_array(1);
        gl::vertex_attrib_pointer(1, 4, gl::kFloat, gl::kFalse, cstride, reinterpret_cast<const void*>(offsetof(ChunkInstance, ox)));
        gl::vertex_attrib_divisor(1, 1);
        gl::enable_vertex_attrib_array(2);
        gl::vertex_attrib_pointer(2, 1, gl::kFloat, gl::kFalse, cstride, reinterpret_cast<const void*>(offsetof(ChunkInstance, layer)));
        gl::vertex_attrib_divisor(2, 1);
        gl::enable_vertex_attrib_array(3);
        gl::vertex_attrib_pointer(3, 2, gl::kFloat, gl::kFalse, cstride, reinterpret_cast<const void*>(offsetof(ChunkInstance, mx)));
        gl::vertex_attrib_divisor(3, 1);
    };
    for (const auto buffer : {chunk_inst_vbo_, water_chunk_inst_vbo_}) {
        gl::bind_buffer(gl::kArrayBuffer, buffer);
        gl::buffer_data(gl::kArrayBuffer,
                        static_cast<gl::GLsizeiptr>(static_cast<size_t>(std::max(kMaxDesktopSlots, kMaxWebSlots)) * sizeof(ChunkInstance)),
                        nullptr, gl::kStreamDraw);
    }
    setup_chunk_vao(quad_vao_, chunk_inst_vbo_, quad_vbo_);
    setup_chunk_vao(water_quad_vao_, water_chunk_inst_vbo_, quad_vbo_);

    // Subdivided terrain heightfield grid (4x4 quads/tile desktop, 2x2 quads/tile WebGL2) for Hyperrealism & 3D rolling hills.
    {
#if defined(__EMSCRIPTEN__)
        constexpr uint32_t kSub = 64u;
#else
        constexpr uint32_t kSub = 128u;
#endif
        constexpr uint32_t kVertsPerSide = kSub + 1u;
        std::vector<float> gv;
        gv.reserve(static_cast<size_t>(kVertsPerSide) * static_cast<size_t>(kVertsPerSide) * 2u);
        const float inv_sub = 1.0f / static_cast<float>(kSub);
        for (uint32_t j = 0u; j <= kSub; ++j) {
            const float v = static_cast<float>(j) * inv_sub;
            for (uint32_t i = 0u; i <= kSub; ++i) {
                gv.push_back(static_cast<float>(i) * inv_sub);
                gv.push_back(v);
            }
        }
        std::vector<uint32_t> gi;
        gi.reserve(static_cast<size_t>(kSub) * static_cast<size_t>(kSub) * 6u);
        for (uint32_t j = 0u; j < kSub; ++j) {
            for (uint32_t i = 0u; i < kSub; ++i) {
                const uint32_t v00 = j * kVertsPerSide + i;
                const uint32_t v10 = v00 + 1u;
                const uint32_t v01 = v00 + kVertsPerSide;
                const uint32_t v11 = v01 + 1u;
                // CCW winding matching kQuadVerts when viewed from +Y: (0,0)->(0,1)->(1,1) and (0,0)->(1,1)->(1,0)
                gi.push_back(v00); gi.push_back(v11); gi.push_back(v10);
                gi.push_back(v00); gi.push_back(v01); gi.push_back(v11);
            }
        }
        gl::gen_vertex_arrays(1, &hyper_grid_vao_);
        gl::gen_buffers(1, &hyper_grid_vbo_);
        gl::gen_buffers(1, &hyper_grid_ibo_);
        gl::gen_vertex_arrays(1, &water_grid_vao_);
        gl::bind_buffer(gl::kArrayBuffer, hyper_grid_vbo_);
        gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(gv.size() * sizeof(float)), gv.data(), gl::kStaticDraw);
        setup_chunk_vao(hyper_grid_vao_, chunk_inst_vbo_, hyper_grid_vbo_);
        gl::bind_buffer(gl::kElementArrayBuffer, hyper_grid_ibo_);
        gl::buffer_data(gl::kElementArrayBuffer, static_cast<gl::GLsizeiptr>(gi.size() * sizeof(uint32_t)), gi.data(), gl::kStaticDraw);
        setup_chunk_vao(water_grid_vao_, water_chunk_inst_vbo_, hyper_grid_vbo_);
        gl::bind_buffer(gl::kElementArrayBuffer, hyper_grid_ibo_);
        hyper_grid_index_count_ = static_cast<uint32_t>(gi.size());
    }
    gl::bind_vertex_array(0u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);

    gl::gen_vertex_arrays(1, &empty_vao_);

    // Reusable scratch buffers for halo-preserving separable Gaussian chunk blur (+1 tile extra margin per side)
    constexpr int32_t kScratchSize = kChunkTexSize + 2 * kChunkPpt;
    gl::gen_framebuffers(1, &mask_fbo_);
    scratch_a_ = create_rgba_tex_linear(nullptr, kScratchSize, kScratchSize);
    scratch_b_ = create_rgba_tex_linear(nullptr, kScratchSize, kScratchSize);

    auto init_ground_samplers = [](GlShaderProgram& prog) {
        prog.use();
        prog.set_int("u_atlasTex", 0);
        prog.set_int("u_mapTex", 1);
        prog.set_int("u_maskArray", 2);
        prog.set_int("u_shadowMap", 3);
        prog.set_int("u_fogTex", 4);
        prog.set_int("u_noiseTex", 5);
        prog.set_int("u_detailLut", 6);
#if defined(__EMSCRIPTEN__)
        prog.set_int("u_bakedLandArray", 7);
        prog.set_int("u_shadowDynMap", 8);
        prog.set_int("u_elevTex", 9);
#else
        prog.set_int("u_elevTex", 12);
#endif
        prog.set_vec2("u_atlasGrid", 16.0f, 15.0f);
    };
    init_ground_samplers(land_prog_);
#if !defined(__EMSCRIPTEN__)
    init_ground_samplers(hyper_land_prog_);
#endif
#if defined(__EMSCRIPTEN__)
    init_ground_samplers(land_prog_full_);
#endif
    init_ground_samplers(bed_prog_);
    init_ground_samplers(water_prog_);

    bank_prog_.use();
    bank_prog_.set_int("u_fogTex", 4);
    bank_prog_.set_int("u_detailLut", 6);

    basin_prog_.use();
    basin_prog_.set_int("u_fogTex", 4);

    stitch_prog_.use();
    stitch_prog_.set_int("u_mapTex", 0);
    stitch_prog_.set_int("u_atlasMask", 1);
    stitch_prog_.set_vec2("u_atlasGrid", 16.0f, 15.0f);

    blur_prog_.use();
    blur_prog_.set_int("u_srcTex", 0);
#if defined(__EMSCRIPTEN__)
    land_bake_prog_.use();
    land_bake_prog_.set_int("u_mapTex", 0);
    land_bake_prog_.set_int("u_maskArray", 1);
    land_bake_prog_.set_int("u_noiseTex", 2);
    land_bake_prog_.set_int("u_detailLut", 3);
    land_mip_prog_.use();
    land_mip_prog_.set_int("u_tex", 0);
#endif
    gl::use_program(0u);

    static_vram_bytes_ =
        static_cast<uint64_t>(g_img.width) * static_cast<uint64_t>(g_img.height) * 4ull +
        static_cast<uint64_t>(m_img.width) * static_cast<uint64_t>(m_img.height) * 4ull +
        256ull * 256ull * 4ull +
#if !defined(__EMSCRIPTEN__) && !defined(__APPLE__)
        2048ull * 2048ull * 2ull +
#else
        (static_cast<uint64_t>(kDetailLutSize) * static_cast<uint64_t>(kDetailLutSize) *
         static_cast<uint64_t>(kDetailLutLayers) * 4ull * 4ull) / 3ull +
#endif
        static_cast<uint64_t>(kScratchSize) * static_cast<uint64_t>(kScratchSize) * 8ull;
    vram_bytes_ = static_vram_bytes_;
    return true;
}

void TerrainRenderer3D::destroy_pond_banks() noexcept {
    if (gl::loaded()) {
        if (bank_ibo_ != 0u) gl::delete_buffers(1, &bank_ibo_);
        if (bank_vbo_ != 0u) gl::delete_buffers(1, &bank_vbo_);
        if (bank_vao_ != 0u) gl::delete_vertex_arrays(1, &bank_vao_);
    }
    bank_ibo_ = bank_vbo_ = bank_vao_ = 0u;
    bank_index_count_ = 0u;
    bank_vram_bytes_ = 0u;
}

void TerrainRenderer3D::rebuild_pond_banks(const ants::sim::Grid& grid) {
    destroy_pond_banks();
    if (cols_ == 0u || rows_ == 0u || map_rgba_.size() < static_cast<size_t>(cols_) * static_cast<size_t>(rows_) * 4u) return;

    bool any_water = false;
    std::vector<uint8_t> tile_row_water(rows_, 0u);
    for (uint32_t r = 0u; r < rows_; ++r) {
        for (uint32_t c = 0u; c < cols_; ++c) {
            if (grid.get_cell(c, r).terrain_type == ants::sim::TERRAIN_WATER) {
                any_water = true;
                tile_row_water[r] = 1u;
                break;
            }
        }
    }
    if (!any_water) return;

    const int32_t cols_i = static_cast<int32_t>(cols_), rows_i = static_cast<int32_t>(rows_);
    const int32_t max_fx = cols_i * 4 - 1, max_fz = rows_i * 4 - 1;
    auto sample_raw4 = [&](int32_t fx, int32_t fz) -> float {
        fx = std::clamp(fx, 0, max_fx);
        fz = std::clamp(fz, 0, max_fz);
        const uint32_t tc = static_cast<uint32_t>(fx / 4), tr = static_cast<uint32_t>(fz / 4);
        return (grid.get_cell(tc, tr).terrain_type == ants::sim::TERRAIN_WATER) ? 1.0f : 0.0f;
    };

    // Quarter-tile shoreline. At the mask's sigma of 5.6/24 tiles the
    // immediate neighbours have ~56% of the central weight.
    const int32_t sw = cols_i * 4 + 1, sh = rows_i * 4 + 1;
    const size_t sw_sz = static_cast<size_t>(sw), gcount = sw_sz * static_cast<size_t>(sh);
    std::vector<uint8_t> gz_active(static_cast<size_t>(sh), 0u);
    for (int32_t tr = 0; tr < rows_i; ++tr) {
        if (tile_row_water[static_cast<size_t>(tr)] == 0u) continue;
        const int32_t g0 = std::max(0, tr * 4 - 2);
        const int32_t g1 = std::min(sh - 1, (tr + 1) * 4 + 2);
        for (int32_t gz = g0; gz <= g1; ++gz) gz_active[static_cast<size_t>(gz)] = 1u;
    }

    std::vector<float> field(gcount, 0.0f), tmp(gcount, 0.0f), sm(gcount, 0.0f);
    for (int32_t gz = 0; gz < sh; ++gz) {
        if (gz_active[static_cast<size_t>(gz)] == 0u) continue;
        const size_t ro = static_cast<size_t>(gz) * sw_sz;
        for (int32_t gx = 0; gx < sw; ++gx) {
            field[ro + static_cast<size_t>(gx)] = 0.25f * (
                sample_raw4(gx - 1, gz - 1) + sample_raw4(gx, gz - 1) +
                sample_raw4(gx - 1, gz)     + sample_raw4(gx, gz));
        }
    }
    for (int32_t gz = 0; gz < sh; ++gz) {
        if (gz_active[static_cast<size_t>(gz)] == 0u) continue;
        const size_t ro = static_cast<size_t>(gz) * sw_sz;
        for (int32_t gx = 0; gx < sw; ++gx) {
            const size_t xl = static_cast<size_t>(std::max(0, gx - 1)), xc = static_cast<size_t>(gx);
            const size_t xr = static_cast<size_t>(std::min(sw - 1, gx + 1));
            tmp[ro + xc] = 0.265f * field[ro + xl] + 0.47f * field[ro + xc] + 0.265f * field[ro + xr];
        }
    }
    for (int32_t gz = 0; gz < sh; ++gz) {
        if (gz_active[static_cast<size_t>(gz)] == 0u) continue;
        const size_t yu = static_cast<size_t>(std::max(0, gz - 1)) * sw_sz;
        const size_t yc = static_cast<size_t>(gz) * sw_sz;
        const size_t yd = static_cast<size_t>(std::min(sh - 1, gz + 1)) * sw_sz;
        for (int32_t gx = 0; gx < sw; ++gx) {
            const size_t x = static_cast<size_t>(gx);
            const float s = 0.265f * tmp[yu + x] + 0.47f * tmp[yc + x] + 0.265f * tmp[yd + x];
            const float u = std::clamp((s - 0.22f) * (1.0f / 0.56f), 0.0f, 1.0f);
            sm[yc + x] = u * u * (3.0f - 2.0f * u);
        }
    }

    struct BankVert { float px, py, pz, nx, ny, nz, cr, cg, cb; };
    // 5 curved shoreline stations: [inwardOffset, y, slopeH, slopeY, r, g, b]; Ring 0 tucks -0.26 under Pass 0 land
    // so curved concave water bays never expose pinhole gaps to the sky clear color behind the bank rim.
    static constexpr float kRings[5][7] = {
        {-0.26f, -0.012f, 0.06f, 1.00f, 0.067f, 0.048f, 0.030f},
        {-0.01f, -0.037f, 0.13f, 0.99f, 0.053f, 0.042f, 0.030f},
        { 0.16f, -0.086f, 0.36f, 0.93f, 0.030f, 0.037f, 0.042f},
        { 0.34f, -0.205f, 0.63f, 0.78f, 0.014f, 0.030f, 0.067f},
        { 0.49f, -0.385f, 0.73f, 0.68f, 0.006f, 0.024f, 0.098f},
    };
    static constexpr int8_t kMsTable[16][2] = {
        {-1, -1}, { 0,  3}, { 1,  0}, { 1,  3}, { 2,  1}, {-1, -1}, { 2,  0}, { 2,  3},
        { 3,  2}, { 0,  2}, {-1, -1}, { 1,  2}, { 3,  1}, { 0,  1}, { 3,  0}, {-1, -1},
    };

    const float max_x = static_cast<float>(cols_), max_z = static_cast<float>(rows_);
    const float sw_max = static_cast<float>(sw - 1) - 1e-4f, sh_max = static_cast<float>(sh - 1) - 1e-4f;
    auto sample_sm = [&](float wx, float wz) -> float {
        const float fx = std::clamp(wx * 4.0f, 0.0f, sw_max), fz = std::clamp(wz * 4.0f, 0.0f, sh_max);
        const int32_t ix = static_cast<int32_t>(fx), iz = static_cast<int32_t>(fz);
        const float tx = fx - static_cast<float>(ix), tz = fz - static_cast<float>(iz);
        const size_t r0 = static_cast<size_t>(iz) * sw_sz + static_cast<size_t>(ix), r1 = r0 + sw_sz;
        return (sm[r0] * (1.0f - tx) + sm[r0 + 1u] * tx) * (1.0f - tz) +
               (sm[r1] * (1.0f - tx) + sm[r1 + 1u] * tx) * tz;
    };
    auto inward_dir = [&](float wx, float wz, float fb_x, float fb_z, float& ox, float& oz) {
        const float gx = sample_sm(wx + 0.125f, wz) - sample_sm(wx - 0.125f, wz);
        const float gz = sample_sm(wx, wz + 0.125f) - sample_sm(wx, wz - 0.125f);
        const float len = std::sqrt(gx * gx + gz * gz);
        ox = (len > 1e-4f) ? (gx / len) : fb_x;
        oz = (len > 1e-4f) ? (gz / len) : fb_z;
    };

    constexpr uint32_t kMaxSegs = 96000u;
    constexpr float kIso = 0.519f;
    std::vector<BankVert> verts;
    std::vector<uint32_t> indices;
    uint32_t seg_count = 0u;

    auto emit_seg = [&](float ax, float az, float bx, float bz) {
        if (seg_count >= kMaxSegs || (az >= max_z - 0.02f && bz >= max_z - 0.02f)) return;
        const float dx = bx - ax, dz = bz - az, seg_len = std::sqrt(dx * dx + dz * dz);
        if (seg_len < 1e-4f) return;
        const float fb_x = -dz / seg_len, fb_z = dx / seg_len;
        float ex[2] = {ax, bx}, ez[2] = {az, bz}, eix[2] = {fb_x, fb_x}, eiz[2] = {fb_z, fb_z};
        inward_dir(ax, az, fb_x, fb_z, eix[0], eiz[0]);
        inward_dir(bx, bz, fb_x, fb_z, eix[1], eiz[1]);
        // Approximate the inverse of edgeWarp at mesh resolution. The
        // outer ring covers the finer octaves and interpolation error.
        for (int i = 0; i < 2; ++i) {
            using sim::canyon_rim::value_noise;
            const float x = ex[i], z = ez[i];
            const float dx0 = value_noise(x * 0.83f, z * 0.83f, 0) - 0.5f;
            const float dz0 = value_noise(x * 0.83f, z * 0.83f, 1) - 0.5f;
            const float qx = (0.8f * x - 0.6f * z + 0.24f * dx0) * 2.37f;
            const float qz = (0.6f * x + 0.8f * z + 0.24f * dz0) * 2.37f;
            ex[i] -= 0.165f * dx0 + 0.082f * (value_noise(qx, qz, 0) - 0.5f);
            ez[i] -= 0.165f * dz0 + 0.082f * (value_noise(qx, qz, 1) - 0.5f);
        }
        const uint32_t base_v = static_cast<uint32_t>(verts.size());
        for (int ri = 0; ri < 5; ++ri) {
            const float off = kRings[ri][0], y = kRings[ri][1], sh_n = kRings[ri][2], sy_n = kRings[ri][3];
            for (int ei = 0; ei < 2; ++ei) {
                const float wob = (ri >= 1 && ri <= 3) ? (std::sin(ex[ei] * 3.9f + ez[ei] * 3.3f) * 0.020f) : 0.0f;
                const float shade = 0.88f + 0.22f * (0.5f + 0.5f * std::sin(ex[ei] * 5.3f - ez[ei] * 4.7f + static_cast<float>(ri) * 1.2f));
                const float vx = std::clamp(ex[ei] + eix[ei] * (off + wob), 0.0f, max_x);
                const float vz = std::clamp(ez[ei] + eiz[ei] * (off + wob), 0.0f, max_z);
                const float nlen = std::sqrt((eix[ei] * sh_n) * (eix[ei] * sh_n) + sy_n * sy_n + (eiz[ei] * sh_n) * (eiz[ei] * sh_n));
                verts.push_back(BankVert{vx, y, vz, (eix[ei] * sh_n) / nlen, sy_n / nlen, (eiz[ei] * sh_n) / nlen,
                                         kRings[ri][4] * shade, kRings[ri][5] * shade, kRings[ri][6] * shade});
            }
        }
        for (uint32_t ri = 0u; ri < 4u; ++ri) {
            const uint32_t a = base_v + ri * 2u, b = a + 1u, p2 = a + 2u, p3 = p2 + 1u;
            indices.push_back(a); indices.push_back(p3); indices.push_back(b);
            indices.push_back(a); indices.push_back(p2); indices.push_back(p3);
        }
        ++seg_count;
    };

    for (int32_t gz = 0; gz < sh - 1 && seg_count < kMaxSegs; ++gz) {
        if (gz_active[static_cast<size_t>(gz)] == 0u && gz_active[static_cast<size_t>(gz + 1)] == 0u) continue;
        const size_t row0 = static_cast<size_t>(gz) * sw_sz, row1 = row0 + sw_sz;
        const float z0 = static_cast<float>(gz) * 0.25f, z1 = z0 + 0.25f;
        for (int32_t gx = 0; gx < sw - 1 && seg_count < kMaxSegs; ++gx) {
            const size_t x = static_cast<size_t>(gx);
            const float v00 = sm[row0 + x], v10 = sm[row0 + x + 1u], v11 = sm[row1 + x + 1u], v01 = sm[row1 + x];
            const int m = (v00 >= kIso ? 1 : 0) | (v10 >= kIso ? 2 : 0) | (v11 >= kIso ? 4 : 0) | (v01 >= kIso ? 8 : 0);
            if (m == 0 || m == 15) continue;
            const float x0 = static_cast<float>(gx) * 0.25f, x1 = x0 + 0.25f;
            auto emit_edges = [&](int ea, int eb) {
                auto ep = [&](int e, float& ox, float& oz) {
                    auto t = [](float a, float b) { return std::fabs(b - a) < 1e-6f ? 0.5f : std::clamp((kIso - a) / (b - a), 0.02f, 0.98f); };
                    if (e == 0) { ox = x0 + 0.25f * t(v00, v10); oz = z0; }
                    else if (e == 1) { ox = x1; oz = z0 + 0.25f * t(v10, v11); }
                    else if (e == 2) { ox = x0 + 0.25f * t(v01, v11); oz = z1; }
                    else { ox = x0; oz = z0 + 0.25f * t(v00, v01); }
                };
                float ax = 0.0f, az = 0.0f, bx = 0.0f, bz = 0.0f;
                ep(ea, ax, az); ep(eb, bx, bz);
                emit_seg(ax, az, bx, bz);
            };
            if (m == 5) {
                if (0.25f * (v00 + v10 + v11 + v01) >= kIso) { emit_edges(0, 1); emit_edges(2, 3); }
                else { emit_edges(0, 3); emit_edges(2, 1); }
            } else if (m == 10) {
                if (0.25f * (v00 + v10 + v11 + v01) >= kIso) { emit_edges(3, 0); emit_edges(1, 2); }
                else { emit_edges(1, 0); emit_edges(3, 2); }
            } else {
                emit_edges(kMsTable[m][0], kMsTable[m][1]);
            }
        }
    }

    if (indices.empty()) return;
    gl::gen_vertex_arrays(1, &bank_vao_);
    gl::gen_buffers(1, &bank_vbo_);
    gl::gen_buffers(1, &bank_ibo_);
    if (bank_vao_ == 0u || bank_vbo_ == 0u || bank_ibo_ == 0u) { destroy_pond_banks(); return; }

    gl::bind_vertex_array(bank_vao_);
    gl::bind_buffer(gl::kArrayBuffer, bank_vbo_);
    const size_t vbytes = verts.size() * sizeof(BankVert);
    gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(vbytes), verts.data(), gl::kStaticDraw);
    const gl::GLsizei bstride = static_cast<gl::GLsizei>(sizeof(BankVert));
    gl::enable_vertex_attrib_array(0);
    gl::vertex_attrib_pointer(0, 3, gl::kFloat, gl::kFalse, bstride, reinterpret_cast<const void*>(offsetof(BankVert, px)));
    gl::enable_vertex_attrib_array(1);
    gl::vertex_attrib_pointer(1, 3, gl::kFloat, gl::kFalse, bstride, reinterpret_cast<const void*>(offsetof(BankVert, nx)));
    gl::enable_vertex_attrib_array(2);
    gl::vertex_attrib_pointer(2, 3, gl::kFloat, gl::kFalse, bstride, reinterpret_cast<const void*>(offsetof(BankVert, cr)));

    gl::bind_buffer(gl::kElementArrayBuffer, bank_ibo_);
    const size_t ibytes = indices.size() * sizeof(uint32_t);
    gl::buffer_data(gl::kElementArrayBuffer, static_cast<gl::GLsizeiptr>(ibytes), indices.data(), gl::kStaticDraw);
    gl::bind_vertex_array(0u);

    bank_index_count_ = static_cast<uint32_t>(indices.size());
    bank_vram_bytes_ = static_cast<uint64_t>(vbytes + ibytes);
}

void TerrainRenderer3D::destroy_map_resources() noexcept {
    destroy_pond_banks();
    if (gl::loaded()) {
        if (map_tex_ != 0u) gl::delete_textures(1, &map_tex_);
        if (fog_tex_ != 0u) gl::delete_textures(1, &fog_tex_);
        if (elev_tex_ != 0u) gl::delete_textures(1, &elev_tex_);
        if (mask_array_ != 0u) gl::delete_textures(1, &mask_array_);
#if defined(__EMSCRIPTEN__)
        if (baked_land_array_ != 0u) gl::delete_textures(1, &baked_land_array_);
#endif
    }
    map_tex_ = 0u;
    fog_tex_ = 0u;
    elev_tex_ = 0u;
    mask_array_ = 0u;
#if !defined(__EMSCRIPTEN__)
    if (gl::loaded() && height_array_ != 0u) gl::delete_textures(1, &height_array_);
    height_array_ = 0u;
    drop_hyper_height_readbacks();
    heights_.clear();
    height_ready_.clear();
#endif
#if defined(__EMSCRIPTEN__)
    baked_land_array_ = 0u;
#endif
    mask_slots_allocated_ = 0;
    lru_.clear();
    visible_chunks_.clear();
    chunk_instances_.clear();
    water_chunk_instances_.clear();
    chunk_water_spans_.clear();
    chunks_x_ = chunks_y_ = 0;
    cols_ = rows_ = 0u;
    map_rgba_.clear();
    scratch_map_rgba_.clear();
    cached_cell_sig_.clear();
    cached_any_fire_ = false;
    fog_bytes_.clear();
    scratch_fog_bytes_.clear();
    fog_raw_cache_.clear();
    fog_all_revealed_ = false;
    map_uploaded_ = fog_uploaded_ = elev_uploaded_ = false;
    has_sim_elevation_ = false;
    sim_elev_sig_ = 0u;
    sim_elev_tiles_.clear();
    elev_rgba_.clear();
    prebake_pending_ = false;
    last_chunks_baked_ = 0u;
    last_sync_match_ms_ = UINT32_MAX;
    last_sync_fog_ = false;
    last_sync_level_set_ = false;
    last_sync_hud_team_ = 255u;
    last_sync_grid_data_ = 0u;
    last_sync_tile_anim_data_ = 0u;
    last_sync_tile_anim_size_ = 0u;
    last_sync_fog_data_ = 0u;
    last_sync_fog_size_ = 0u;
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
        if (noise_tex_ != 0u) gl::delete_textures(1, &noise_tex_);
        if (detail_lut_tex_ != 0u) gl::delete_textures(1, &detail_lut_tex_);
        if (water_chunk_inst_vbo_ != 0u) gl::delete_buffers(1, &water_chunk_inst_vbo_);
        if (water_quad_vao_ != 0u) gl::delete_vertex_arrays(1, &water_quad_vao_);
        if (chunk_inst_vbo_ != 0u) gl::delete_buffers(1, &chunk_inst_vbo_);
        if (hyper_grid_ibo_ != 0u) gl::delete_buffers(1, &hyper_grid_ibo_);
        if (hyper_grid_vbo_ != 0u) gl::delete_buffers(1, &hyper_grid_vbo_);
        if (water_grid_vao_ != 0u) gl::delete_vertex_arrays(1, &water_grid_vao_);
        if (hyper_grid_vao_ != 0u) gl::delete_vertex_arrays(1, &hyper_grid_vao_);
        if (quad_vbo_ != 0u) gl::delete_buffers(1, &quad_vbo_);
        if (quad_vao_ != 0u) gl::delete_vertex_arrays(1, &quad_vao_);
        if (empty_vao_ != 0u) gl::delete_vertex_arrays(1, &empty_vao_);
    }
    scratch_a_ = scratch_b_ = mask_fbo_ = 0u;
    atlas_tex_ = mask_atlas_tex_ = noise_tex_ = detail_lut_tex_ = water_chunk_inst_vbo_ = water_quad_vao_ = 0u;
    chunk_inst_vbo_ = quad_vbo_ = quad_vao_ = empty_vao_ = 0u;
    water_grid_vao_ = hyper_grid_vao_ = hyper_grid_vbo_ = hyper_grid_ibo_ = 0u;
    hyper_grid_index_count_ = 0u;
    chunk_inst_vbo_cap_ = 0u;
    water_chunk_inst_vbo_cap_ = 0u;
    land_prog_.destroy();
#if defined(__EMSCRIPTEN__)
    land_prog_full_.destroy();
#endif
    bed_prog_.destroy();
    water_prog_.destroy();
    bank_prog_.destroy();
    basin_prog_.destroy();
    stitch_prog_.destroy();
    blur_prog_.destroy();
#if !defined(__EMSCRIPTEN__)
    hyper_land_prog_.destroy();
    height_prog_.destroy();
#endif
#if defined(__EMSCRIPTEN__)
    land_bake_prog_.destroy();
    land_mip_prog_.destroy();
#endif
    static_vram_bytes_ = 0u;
    vram_bytes_ = 0u;
}

void TerrainRenderer3D::invalidate_map() noexcept {
    map_uploaded_ = false;
    fog_uploaded_ = false;
    elev_uploaded_ = false;
    sim_elev_sig_ = 0u;
    fog_all_revealed_ = false;
    fog_raw_cache_.clear();
    cached_cell_sig_.clear();
    cached_any_fire_ = false;
    prebake_pending_ = false;
    last_chunks_baked_ = 0u;
    last_sync_match_ms_ = UINT32_MAX;
    last_sync_fog_ = false;
    last_sync_level_set_ = false;
    last_sync_hud_team_ = 255u;
    last_sync_grid_data_ = 0u;
    last_sync_tile_anim_data_ = 0u;
    last_sync_tile_anim_size_ = 0u;
    last_sync_fog_data_ = 0u;
    last_sync_fog_size_ = 0u;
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

    auto set_tex_clamp = [](gl::GLenum target, gl::GLenum filter) {
        gl::tex_parameter_i(target, gl::kTextureMinFilter, static_cast<gl::GLint>(filter));
        gl::tex_parameter_i(target, gl::kTextureMagFilter, static_cast<gl::GLint>(filter));
        gl::tex_parameter_i(target, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_parameter_i(target, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    };
    gl::bind_texture(gl::kTexture2DArray, mask_array_);
    set_tex_clamp(gl::kTexture2DArray, gl::kLinear);
#if !defined(__EMSCRIPTEN__)
    gl::apply_anisotropy(gl::kTexture2DArray, 8.0f);
#endif
    gl::tex_image_3d(gl::kTexture2DArray, 0, static_cast<gl::GLint>(gl::kRgba8),
                     kChunkTexSize, kChunkTexSize, want_slots, 0,
                     gl::kRgba, gl::kUnsignedByte, nullptr);
#if defined(__EMSCRIPTEN__)
    if (baked_land_array_ != 0u) gl::delete_textures(1, &baked_land_array_);
    gl::gen_textures(1, &baked_land_array_);
    if (baked_land_array_ == 0u) {
        gl::bind_texture(gl::kTexture2DArray, 0u);
        return false;
    }
    gl::bind_texture(gl::kTexture2DArray, baked_land_array_);
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinearMipmapLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::apply_anisotropy(gl::kTexture2DArray, 4.0f);
    gl::tex_image_3d(gl::kTexture2DArray, 0, static_cast<gl::GLint>(gl::kRgba8),
                     kBakedLandTexSize, kBakedLandTexSize, want_slots, 0,
                     gl::kRgba, gl::kUnsignedByte, nullptr);
    gl::generate_mipmap(gl::kTexture2DArray);
#endif
    gl::bind_texture(gl::kTexture2DArray, 0u);

    mask_slots_allocated_ = want_slots;
    lru_.assign(static_cast<size_t>(want_slots), ChunkSlot{});
    return true;
}

void TerrainRenderer3D::sync_map_and_fog(const ants::sim::Grid& grid,
                                         const ants::sim::WorldState& world,
                                         const std::vector<int32_t>& tile_anim_id,
                                         bool level_set,
                                         uint8_t hud_team_id) {
    const uint32_t cols = grid.width();
    const uint32_t rows = grid.height();
    if (cols == 0u || rows == 0u) return;

    if (canyon_ != grid.canyon() || volcano_ != grid.volcano()) elev_uploaded_ = false;
    canyon_ = grid.canyon();
    volcano_ = grid.volcano();
    if (canyon_) decks_ = grid.platforms();
    else decks_ = {};
    const uintptr_t grid_data = reinterpret_cast<uintptr_t>(grid.cells().data());
    const uintptr_t tile_anim_data = reinterpret_cast<uintptr_t>(tile_anim_id.data());
    const size_t tile_anim_size = tile_anim_id.size();
    const bool use_tactical_fog = world.fog_of_war_enabled && world.fog_tactical && !world.fog_visibility.empty();
    const uintptr_t fog_data = !world.fog_of_war_enabled ? 0u
        : (use_tactical_fog ? reinterpret_cast<uintptr_t>(world.fog_visibility.data())
                            : reinterpret_cast<uintptr_t>(world.fog_revealed.data()));
    const size_t fog_size = !world.fog_of_war_enabled ? 0u
        : (use_tactical_fog ? world.fog_visibility.size() : world.fog_revealed.size());

    const bool resized = (cols != cols_ || rows != rows_);
    const bool same_alliances = last_sync_alliances_ == world.player_alliances &&
                                last_sync_alliance_masks_ == world.player_alliance_masks;
    // Fog bytes and fire owners can change in place even at a frozen match clock.
    // With fog enabled, always reach the raw byte comparison and cell signature scan.
    if (!world.fog_of_war_enabled && same_alliances && !resized && map_uploaded_ && fog_uploaded_ && elev_uploaded_ &&
        grid.has_elevation() == has_sim_elevation_ &&
        world.match_time_remaining_ms > 0u &&
        world.match_time_remaining_ms == last_sync_match_ms_ &&
        world.fog_of_war_enabled == last_sync_fog_ &&
        use_tactical_fog == last_sync_fog_tactical_ &&
        level_set == last_sync_level_set_ &&
        hud_team_id == last_sync_hud_team_ &&
        grid_data == last_sync_grid_data_ &&
        tile_anim_data == last_sync_tile_anim_data_ &&
        tile_anim_size == last_sync_tile_anim_size_ &&
        fog_data == last_sync_fog_data_ &&
        fog_size == last_sync_fog_size_) {
        return;
    }
    if (resized) {
        destroy_map_resources();
        cols_ = cols;
        rows_ = rows;
        ensure_mask_cache(cols, rows);

        auto set_2d_clamp = [](gl::GLenum filter) {
            gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(filter));
            gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(filter));
            gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
            gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
        };
        gl::gen_textures(1, &map_tex_);
        gl::bind_texture(gl::kTexture2D, map_tex_);
        set_2d_clamp(gl::kNearest);
        gl::gen_textures(1, &fog_tex_);
        gl::bind_texture(gl::kTexture2D, fog_tex_);
        set_2d_clamp(gl::kLinear);
        gl::gen_textures(1, &elev_tex_);
        gl::bind_texture(gl::kTexture2D, elev_tex_);
        set_2d_clamp(gl::kLinear);
        gl::bind_texture(gl::kTexture2D, 0u);

        vram_bytes_ = static_vram_bytes_ +
                      static_cast<uint64_t>(cols) * static_cast<uint64_t>(rows) * 5ull +
                      static_cast<uint64_t>(mask_slots_allocated_) * static_cast<uint64_t>(kChunkTexSize) *
                      static_cast<uint64_t>(kChunkTexSize) * 4ull
#if defined(__EMSCRIPTEN__)
                      + web_baked_land_vram_bytes(mask_slots_allocated_)
#endif
                      ;
    }

    const size_t total_cells = static_cast<size_t>(cols) * static_cast<size_t>(rows);

    // 1. Sync R8 fogTex first (0 = Unexplored, 128 = Explored Shroud, 255 = Active Vision; O(1) when fog is off)
    bool fog_changed = false;
    if (world.fog_of_war_enabled && (!world.fog_revealed.empty() || !world.fog_visibility.empty())) {
        const std::vector<uint8_t>& src_vec = use_tactical_fog ? world.fog_visibility : world.fog_revealed;
        const bool same_raw = fog_uploaded_ && !fog_all_revealed_ &&
                              use_tactical_fog == last_sync_fog_tactical_ &&
                              src_vec.size() == total_cells &&
                              fog_raw_cache_.size() == total_cells &&
                              std::memcmp(fog_raw_cache_.data(), src_vec.data(), total_cells) == 0;
        if (!same_raw) {
            scratch_fog_bytes_.resize(total_cells);
            fog_changed = !fog_uploaded_ || (fog_bytes_.size() != total_cells);
            if (src_vec.size() == total_cells) {
                const uint8_t* raw = src_vec.data();
                fog_raw_cache_.assign(raw, raw + total_cells);
                fog_all_revealed_ = false;
                if (use_tactical_fog) {
                    for (size_t idx = 0u; idx < total_cells; ++idx) {
                        const uint8_t s = raw[idx];
                        const uint8_t v = (s >= 2u) ? uint8_t{255u} : (s == 1u ? uint8_t{128u} : uint8_t{0u});
                        scratch_fog_bytes_[idx] = v;
                        if (!fog_changed && fog_bytes_[idx] != v) fog_changed = true;
                    }
                } else {
                    for (size_t idx = 0u; idx < total_cells; ++idx) {
                        const uint8_t v = raw[idx] != 0u ? uint8_t{255u} : uint8_t{0u};
                        scratch_fog_bytes_[idx] = v;
                        if (!fog_changed && fog_bytes_[idx] != v) fog_changed = true;
                    }
                }
            } else {
                fog_raw_cache_.clear();
                for (uint32_t r = 0u; r < rows; ++r) {
                    for (uint32_t c = 0u; c < cols; ++c) {
                        const size_t idx = static_cast<size_t>(r) * cols + c;
                        const uint8_t s = world.tile_visibility(static_cast<int32_t>(c), static_cast<int32_t>(r));
                        const uint8_t v = (s >= 2u) ? uint8_t{255u} : (s == 1u ? uint8_t{128u} : uint8_t{0u});
                        scratch_fog_bytes_[idx] = v;
                        if (!fog_changed && fog_bytes_[idx] != v) fog_changed = true;
                    }
                }
            }
            if (fog_changed) {
                fog_bytes_.swap(scratch_fog_bytes_);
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
                fog_all_revealed_ = false;
            }
        }
    } else if (!fog_uploaded_ || !fog_all_revealed_ || fog_bytes_.size() != total_cells) {
        fog_bytes_.assign(total_cells, uint8_t{255u});
        fog_raw_cache_.clear();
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
        fog_all_revealed_ = true;
        fog_changed = true;
    }

    // 2. Fast flat dirty scan of terrain + fire signatures: skip full map_rgba_ rebuild when unchanged.
    const auto& cells_vec = grid.cells();
    bool skip_map_rebuild = false;
    if (!resized && same_alliances && map_uploaded_ &&
        cached_cell_sig_.size() == total_cells &&
        cells_vec.size() == total_cells &&
        level_set == last_sync_level_set_ &&
        tile_anim_data == last_sync_tile_anim_data_ &&
        tile_anim_size == last_sync_tile_anim_size_ &&
        world.fog_of_war_enabled == last_sync_fog_ &&
        use_tactical_fog == last_sync_fog_tactical_ &&
        (!cached_any_fire_ || (!fog_changed && hud_team_id == last_sync_hud_team_))) {
        const auto* cells = cells_vec.data();
        const uint32_t* sigs = cached_cell_sig_.data();
        bool any_sig_diff = false;
        for (size_t i = 0u; i < total_cells; ++i) {
            if (pack_terrain_cell_sig(cells[i]) != sigs[i]) {
                any_sig_diff = true;
                break;
            }
        }
        skip_map_rebuild = !any_sig_diff;
    }

    if (!skip_map_rebuild) {
    scratch_map_rgba_.resize(total_cells * 4u);
    cached_cell_sig_.resize(total_cells);
    bool south_water = false;
    bool any_fire = false;
    bool terrain_changed = !map_uploaded_ || (map_rgba_.size() != scratch_map_rgba_.size());
    bool any_map_change = terrain_changed;
    const auto* cells = cells_vec.size() == total_cells ? cells_vec.data() : nullptr;
    const bool fog_fast_vis = use_tactical_fog && world.fog_visibility.size() == total_cells;
    const bool fog_fast_rev = world.fog_of_war_enabled && !use_tactical_fog && world.fog_revealed.size() == total_cells;
    const uint8_t* fog_vis_raw = fog_fast_vis ? world.fog_visibility.data() : nullptr;
    const uint8_t* fog_rev_raw = fog_fast_rev ? world.fog_revealed.data() : nullptr;

    for (uint32_t r = 0u; r < rows; ++r) {
        const size_t row_off = static_cast<size_t>(r) * cols;
        const bool is_south_row = (r + 1u == rows);
        for (uint32_t c = 0u; c < cols; ++c) {
            const size_t idx = row_off + c;
            const auto& cell = cells != nullptr ? cells[idx] : grid.get_cell(c, r);
            cached_cell_sig_[idx] = pack_terrain_cell_sig(cell);
            uint8_t atlas_idx = kAtlasDirt;
            if (level_set && cell.terrain_id < tile_anim_id.size()) {
                const int32_t anim_id = tile_anim_id[cell.terrain_id];
                if (anim_id >= kGroundFirstChdId && anim_id <= kGroundLastChdId) atlas_idx = static_cast<uint8_t>(anim_id - kGroundFirstChdId);
                else if (cell.terrain_type == ants::sim::TERRAIN_WATER) atlas_idx = kAtlasWater;
                else if (cell.is_mud || cell.surface_type == ants::sim::SurfaceType::Mud) atlas_idx = kAtlasMud;
                else if (cell.surface_type == ants::sim::SurfaceType::Slate) atlas_idx = kAtlasSlate;
                else if (cell.surface_type == ants::sim::SurfaceType::Gravel) atlas_idx = kAtlasSand;
            } else {
                if (cell.terrain_type == ants::sim::TERRAIN_WATER) atlas_idx = kAtlasWater;
                else if (cell.is_mud || cell.surface_type == ants::sim::SurfaceType::Mud) atlas_idx = kAtlasMud;
                else if (cell.surface_type == ants::sim::SurfaceType::Slate) atlas_idx = kAtlasSlate;
                else if (cell.surface_type == ants::sim::SurfaceType::Gravel) atlas_idx = kAtlasSand;
            }
            if (is_south_row && cell.terrain_type == ants::sim::TERRAIN_WATER) south_water = true;
            const bool has_fire = cell.has_fire();
            if (has_fire) any_fire = true;
            bool fire_visible = false;
            if (has_fire) {
                if (!world.fog_of_war_enabled) {
                    fire_visible = true;
                } else {
                    const uint8_t vis = fog_vis_raw != nullptr ? fog_vis_raw[idx]
                        : (fog_rev_raw != nullptr ? (fog_rev_raw[idx] != 0u ? uint8_t{2u} : uint8_t{0u})
                                                  : world.tile_visibility(static_cast<int32_t>(c), static_cast<int32_t>(r)));
                    const bool allied_fire = cell.interactive_owner < ants::sim::MAX_PLAYERS &&
                                             world.are_allies(hud_team_id, cell.interactive_owner);
                    fire_visible = (vis >= 2u) || (allied_fire && vis >= 1u);
                }
            }
            const size_t o = idx * 4u;
            const uint8_t fire_u8 = fire_visible ? 255u : 0u;
            scratch_map_rgba_[o + 0u] = atlas_idx;
            scratch_map_rgba_[o + 1u] = fire_u8;
            scratch_map_rgba_[o + 2u] = static_cast<uint8_t>((c * 31u + r * 17u) & 0xFFu);
            // Match the bank mesh even when the artwork depicts a partly dry water tile.
            const uint8_t water = cell.terrain_type == ants::sim::TERRAIN_WATER ? 255u : 0u;
            scratch_map_rgba_[o + 3u] = water;
            if (!terrain_changed && (map_rgba_[o] != atlas_idx || map_rgba_[o + 3u] != water)) {
                terrain_changed = true;
                any_map_change = true;
            } else if (!any_map_change && map_rgba_[o + 1u] != fire_u8) { any_map_change = true; }
        }
    }
    has_south_water_ = south_water;
    cached_any_fire_ = any_fire;

    if (any_map_change) {
        map_rgba_.swap(scratch_map_rgba_);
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
#if !defined(__EMSCRIPTEN__)
            drop_hyper_height_readbacks();
            heights_.clear();
            height_ready_.clear();
#endif
            chunks_x_ = std::max<int32_t>(1, (static_cast<int32_t>(cols) + kChunkTiles - 1) / kChunkTiles);
            chunks_y_ = std::max<int32_t>(1, (static_cast<int32_t>(rows) + kChunkTiles - 1) / kChunkTiles);
            // Build tight per-chunk water sub-rectangles (padded [-1..+1] X, [-2..+1] Z to cover oblique
            // recessed pond floor at y = -1.35 and shoreline meniscus), eliminating ~85-90% dry-land overdraw.
            std::vector<uint8_t> water_pad(total_cells, 0u);
            for (uint32_t r = 0u; r < rows; ++r) {
                for (uint32_t c = 0u; c < cols; ++c) {
                    if (grid.get_cell(c, r).terrain_type == ants::sim::TERRAIN_WATER) {
                        const int32_t c0 = std::max<int32_t>(0, static_cast<int32_t>(c) - 1);
                        const int32_t c1 = std::min<int32_t>(static_cast<int32_t>(cols) - 1, static_cast<int32_t>(c) + 1);
                        const int32_t r0 = std::max<int32_t>(0, static_cast<int32_t>(r) - 2);
                        const int32_t r1 = std::min<int32_t>(static_cast<int32_t>(rows) - 1, static_cast<int32_t>(r) + 1);
                        for (int32_t pr = r0; pr <= r1; ++pr) {
                            const size_t row_off = static_cast<size_t>(pr) * static_cast<size_t>(cols);
                            for (int32_t pc = c0; pc <= c1; ++pc) {
                                water_pad[row_off + static_cast<size_t>(pc)] = 1u;
                            }
                        }
                    }
                }
            }
            chunk_water_spans_.assign(static_cast<size_t>(chunks_x_) * static_cast<size_t>(chunks_y_), {});
            for (int32_t cy = 0; cy < chunks_y_; ++cy) {
                const int32_t r_start = cy * kChunkTiles;
                const int32_t r_end = std::min<int32_t>(static_cast<int32_t>(rows), r_start + kChunkTiles);
                for (int32_t cx = 0; cx < chunks_x_; ++cx) {
                    const int32_t c_start = cx * kChunkTiles;
                    const int32_t c_end = std::min<int32_t>(static_cast<int32_t>(cols), c_start + kChunkTiles);
                    auto& spans = chunk_water_spans_[static_cast<size_t>(cy) * static_cast<size_t>(chunks_x_) + static_cast<size_t>(cx)];
                    int32_t bb_c0 = c_end, bb_c1 = c_start, bb_r0 = r_end, bb_r1 = r_start;
                    for (int32_t r = r_start; r < r_end; ++r) {
                        const size_t row_off = static_cast<size_t>(r) * static_cast<size_t>(cols);
                        int32_t c = c_start;
                        while (c < c_end) {
                            while (c < c_end && water_pad[row_off + static_cast<size_t>(c)] == 0u) ++c;
                            if (c >= c_end) break;
                            const int32_t run_x0 = c;
                            while (c < c_end && water_pad[row_off + static_cast<size_t>(c)] != 0u) ++c;
                            const int32_t run_w = c - run_x0;
                            bb_c0 = std::min(bb_c0, run_x0);
                            bb_c1 = std::max(bb_c1, c);
                            bb_r0 = std::min(bb_r0, r);
                            bb_r1 = std::max(bb_r1, r + 1);
                            bool merged = false;
                            const float fx0 = static_cast<float>(run_x0);
                            const float fw = static_cast<float>(run_w);
                            const float fy = static_cast<float>(r);
                            for (size_t si = spans.size(); si > 0u; --si) {
                                WaterSpan& prev = spans[si - 1u];
                                if (prev.oy + prev.sh < fy - 0.5f) break;
                                if (prev.ox == fx0 && prev.sw == fw && prev.oy + prev.sh == fy) {
                                    prev.sh += 1.0f;
                                    merged = true;
                                    break;
                                }
                            }
                            if (!merged) {
                                spans.push_back(WaterSpan{fx0, fy, fw, 1.0f});
                            }
                        }
                    }
                    if (spans.size() > 48u && bb_c1 > bb_c0 && bb_r1 > bb_r0) {
                        spans.clear();
                        spans.push_back(WaterSpan{
                            static_cast<float>(bb_c0),
                            static_cast<float>(bb_r0),
                            static_cast<float>(bb_c1 - bb_c0),
                            static_cast<float>(bb_r1 - bb_r0),
                        });
                    }
                }
            }
            for (ChunkSlot& s : lru_) { s.cx = -1; s.cy = -1; s.last_used = 0u; }
            prebake_pending_ = (chunks_x_ * chunks_y_ <= kPrebakeMaxChunks);
            rebuild_pond_banks(grid);
            vram_bytes_ = static_vram_bytes_ + bank_vram_bytes_ +
                          static_cast<uint64_t>(cols) * static_cast<uint64_t>(rows) * 5ull +
                          static_cast<uint64_t>(mask_slots_allocated_) * static_cast<uint64_t>(kChunkTexSize) *
                          static_cast<uint64_t>(kChunkTexSize) * 4ull
#if defined(__EMSCRIPTEN__)
                          + web_baked_land_vram_bytes(mask_slots_allocated_)
#endif
                          ;
        }
    }
    }
    sync_sim_elevation(grid);

    last_sync_match_ms_ = world.match_time_remaining_ms;
    last_sync_fog_ = world.fog_of_war_enabled;
    last_sync_fog_tactical_ = use_tactical_fog;
    last_sync_level_set_ = level_set;
    last_sync_hud_team_ = hud_team_id;
    last_sync_alliances_ = world.player_alliances;
    last_sync_alliance_masks_ = world.player_alliance_masks;
    last_sync_grid_data_ = grid_data;
    last_sync_tile_anim_data_ = tile_anim_data;
    last_sync_tile_anim_size_ = tile_anim_size;
    last_sync_fog_data_ = fog_data;
    last_sync_fog_size_ = fog_size;
}

void TerrainRenderer3D::sync_sim_elevation(const ants::sim::Grid& grid) {
    if (cols_ == 0u || rows_ == 0u || elev_tex_ == 0u) return;
    const bool grid_has_elev = grid.has_elevation();
    const size_t total = static_cast<size_t>(cols_) * static_cast<size_t>(rows_);

    uint64_t sig = UINT64_C(14695981039346656037);
    if (grid_has_elev) {
        sig ^= static_cast<uint64_t>(cols_) | (static_cast<uint64_t>(rows_) << 32u);
        sig *= UINT64_C(1099511628211);
        const auto& cells = grid.cells();
        if (cells.size() == total) {
            for (size_t i = 0u; i < total; ++i) {
                const uint32_t v = static_cast<uint32_t>(static_cast<uint16_t>(cells[i].elevation)) |
                                   ((cells[i].terrain_type == ants::sim::TERRAIN_WATER ? 1u : 0u) << 16u);
                sig ^= static_cast<uint64_t>(v);
                sig *= UINT64_C(1099511628211);
            }
        }
    } else {
        sig = 0u;
    }

    if (elev_uploaded_ && grid_has_elev == has_sim_elevation_ && sig == sim_elev_sig_) {
        return;
    }

    sim_elev_sig_ = sig;
    if (!grid_has_elev) {
        has_sim_elevation_ = false;
        sim_elev_tiles_.clear();
        elev_rgba_.assign(4u, 0u);
        elev_rgba_[3u] = 255u;
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, elev_tex_);
        gl::pixel_store_i(gl::kUnpackAlignment, 1);
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), 1, 1, 0,
                         gl::kRgba, gl::kUnsignedByte, elev_rgba_.data());
        gl::bind_texture(gl::kTexture2D, 0u);
        elev_uploaded_ = true;
#if !defined(__EMSCRIPTEN__)
        ++height_revision_;
#endif
        return;
    }

    if (canyon_) {
        // Both flat mesas share one height. Repurpose the linear elevation
        // texture for their extents instead (west RG, east BA, unsigned 8.8).
        namespace rim = sim::canyon_rim;
        sim_elev_tiles_.assign(total, 0.0f);
        if (volcano_) {
            // The caldera shader averages four bilinear taps over CELL coverage,
            // unlike the canyon shader which looks up two extents per row.
            elev_rgba_.assign(4u * total, 0u);
            for (size_t i = 0; i < total; ++i)
                elev_rgba_[4u * i] = grid.cells()[i].elevation != 0 ? 255u : 0u;
        } else {
            elev_rgba_.resize(4u * (rim::kSegments + 1u));
            for (int i = 0; i <= rim::kSegments; ++i) {
                for (int side : {0, 1}) {
                    const auto q = static_cast<uint32_t>(std::lround(rim::extent(i, side) * 256.0f));
                    const auto offset = static_cast<size_t>(4 * i + 2 * side);
                    elev_rgba_[offset] = static_cast<uint8_t>(q >> 8u);
                    elev_rgba_[offset + 1u] = static_cast<uint8_t>(q & 255u);
                }
            }
        }
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, elev_tex_);
        gl::pixel_store_i(gl::kUnpackAlignment, 1);
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8),
                         volcano_ ? static_cast<gl::GLsizei>(cols_) : 1,
                         volcano_ ? static_cast<gl::GLsizei>(rows_) : rim::kSegments + 1, 0,
                         gl::kRgba, gl::kUnsignedByte, elev_rgba_.data());
        gl::bind_texture(gl::kTexture2D, 0u);
        has_sim_elevation_ = elev_uploaded_ = true;
#if !defined(__EMSCRIPTEN__)
        ++height_revision_;
#endif
        return;
    }

    // Two-pass Chebyshev distance to TERRAIN_WATER (capped at 4) so ponds and their 1-tile shore ring stay
    // flat at y = 0.0f while dry hills rise smoothly above the water table.
    std::vector<uint8_t> water_dist(total, 4u);
    for (uint32_t r = 0u; r < rows_; ++r) {
        const size_t ro = static_cast<size_t>(r) * static_cast<size_t>(cols_);
        for (uint32_t c = 0u; c < cols_; ++c) {
            if (grid.get_cell(c, r).terrain_type == ants::sim::TERRAIN_WATER) {
                water_dist[ro + static_cast<size_t>(c)] = 0u;
            }
        }
    }
    for (uint32_t r = 0u; r < rows_; ++r) {
        for (uint32_t c = 0u; c < cols_; ++c) {
            const size_t idx = static_cast<size_t>(r) * static_cast<size_t>(cols_) + static_cast<size_t>(c);
            uint8_t d = water_dist[idx];
            if (d == 0u) continue;
            if (c > 0u) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[idx - 1u] + 1u));
            if (r > 0u) {
                const size_t up = idx - static_cast<size_t>(cols_);
                d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[up] + 1u));
                if (c > 0u) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[up - 1u] + 1u));
                if (c + 1u < cols_) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[up + 1u] + 1u));
            }
            water_dist[idx] = d;
        }
    }
    for (uint32_t rr = rows_; rr > 0u; --rr) {
        const uint32_t r = rr - 1u;
        for (uint32_t cc = cols_; cc > 0u; --cc) {
            const uint32_t c = cc - 1u;
            const size_t idx = static_cast<size_t>(r) * static_cast<size_t>(cols_) + static_cast<size_t>(c);
            uint8_t d = water_dist[idx];
            if (d == 0u) continue;
            if (c + 1u < cols_) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[idx + 1u] + 1u));
            if (r + 1u < rows_) {
                const size_t dn = idx + static_cast<size_t>(cols_);
                d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[dn] + 1u));
                if (c > 0u) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[dn - 1u] + 1u));
                if (c + 1u < cols_) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[dn + 1u] + 1u));
            }
            water_dist[idx] = d;
        }
    }

    constexpr float kElevBaseline = 95.0f;
    constexpr float kElevVisualScale = 0.0048f;
    constexpr float kElevMaxTiles = 4.20f;
    constexpr float kElevTexRange = 4.50f;

    sim_elev_tiles_.assign(total, 0.0f);
    std::vector<float> tmp(total, 0.0f);
    for (uint32_t r = 0u; r < rows_; ++r) {
        const uint32_t edge_r = std::min(r, rows_ - 1u - r);
        const size_t ro = static_cast<size_t>(r) * static_cast<size_t>(cols_);
        for (uint32_t c = 0u; c < cols_; ++c) {
            const size_t idx = ro + static_cast<size_t>(c);
            const uint8_t wd = water_dist[idx];
            if (wd <= 1u) {
                sim_elev_tiles_[idx] = 0.0f;
                continue;
            }
            const uint32_t edge_d = std::min(edge_r, std::min(c, cols_ - 1u - c));
            if (edge_d == 0u) {
                sim_elev_tiles_[idx] = 0.0f;
                continue;
            }
            const float pond_w = (wd == 2u) ? 0.32f : ((wd == 3u) ? 0.72f : 1.0f);
            const float edge_w = (edge_d == 1u) ? 0.35f : ((edge_d == 2u) ? 0.75f : 1.0f);
            const float raw = (static_cast<float>(grid.get_cell(c, r).elevation) + kElevBaseline) * kElevVisualScale;
            sim_elev_tiles_[idx] = std::clamp(raw, 0.0f, kElevMaxTiles) * pond_w * edge_w;
        }
    }

    // Level a smooth terrace plateau under each 4x4 anthill footprint so mound rims and bottlecaps sit 100% flush.
    struct HillPad { int32_t bx; int32_t by; float h; };
    std::vector<HillPad> hill_pads;
    hill_pads.reserve(grid.anthills().size());
    for (const auto& ah : grid.anthills()) {
        const int32_t bx = static_cast<int32_t>(ah.x);
        const int32_t by = static_cast<int32_t>(ah.y);
        float sum = 0.0f;
        int count = 0;
        for (int32_t dy = 0; dy <= 3; ++dy) {
            for (int32_t dx = 0; dx <= 3; ++dx) {
                const int32_t gx = bx + dx;
                const int32_t gy = by + dy;
                if (gx >= 0 && gy >= 0 && gx < static_cast<int32_t>(cols_) && gy < static_cast<int32_t>(rows_)) {
                    const size_t idx = static_cast<size_t>(gy) * static_cast<size_t>(cols_) + static_cast<size_t>(gx);
                    sum += sim_elev_tiles_[idx];
                    ++count;
                }
            }
        }
        const float pad_h = (count > 0) ? (sum / static_cast<float>(count)) : 0.0f;
        hill_pads.push_back(HillPad{bx, by, pad_h});
        for (int32_t dy = -1; dy <= 4; ++dy) {
            for (int32_t dx = -1; dx <= 4; ++dx) {
                const int32_t gx = bx + dx;
                const int32_t gy = by + dy;
                if (gx < 0 || gy < 0 || gx >= static_cast<int32_t>(cols_) || gy >= static_cast<int32_t>(rows_)) continue;
                const size_t idx = static_cast<size_t>(gy) * static_cast<size_t>(cols_) + static_cast<size_t>(gx);
                if (water_dist[idx] <= 1u) continue;
                const bool inner = (dx >= 0 && dx <= 3 && dy >= 0 && dy <= 3);
                const float w = inner ? 1.0f : 0.55f;
                sim_elev_tiles_[idx] = sim_elev_tiles_[idx] * (1.0f - w) + pad_h * w;
            }
        }
    }

    // Keep engineered plateau/ramp cliff faces crisp with 1 smooth pass while organic rolling hills keep 2 passes.
    float max_tile_step = 0.0f;
    for (uint32_t r = 0u; r < rows_; ++r) {
        const size_t ro = static_cast<size_t>(r) * static_cast<size_t>(cols_);
        for (uint32_t c = 0u; c + 1u < cols_; ++c) {
            if (r + 1u < rows_) {
                max_tile_step = std::max(max_tile_step, std::abs(sim_elev_tiles_[ro + c + cols_] - sim_elev_tiles_[ro + c]));
            }
            max_tile_step = std::max(max_tile_step, std::abs(sim_elev_tiles_[ro + c + 1u] - sim_elev_tiles_[ro + c]));
        }
    }
    const int blur_passes = (max_tile_step > 0.25f) ? 1 : 2;
    for (int pass = 0; pass < blur_passes; ++pass) {
        for (uint32_t r = 0u; r < rows_; ++r) {
            const size_t ro = static_cast<size_t>(r) * static_cast<size_t>(cols_);
            for (uint32_t c = 0u; c < cols_; ++c) {
                const size_t cl = static_cast<size_t>(c > 0u ? (c - 1u) : 0u);
                const size_t cr = static_cast<size_t>((c + 1u < cols_) ? (c + 1u) : (cols_ - 1u));
                tmp[ro + static_cast<size_t>(c)] =
                    0.25f * sim_elev_tiles_[ro + cl] +
                    0.50f * sim_elev_tiles_[ro + static_cast<size_t>(c)] +
                    0.25f * sim_elev_tiles_[ro + cr];
            }
        }
        for (uint32_t r = 0u; r < rows_; ++r) {
            const size_t ru = static_cast<size_t>(r > 0u ? (r - 1u) : 0u) * static_cast<size_t>(cols_);
            const size_t rc = static_cast<size_t>(r) * static_cast<size_t>(cols_);
            const size_t rd = static_cast<size_t>((r + 1u < rows_) ? (r + 1u) : (rows_ - 1u)) * static_cast<size_t>(cols_);
            for (uint32_t c = 0u; c < cols_; ++c) {
                const size_t idx = rc + static_cast<size_t>(c);
                const bool pinned_zero = (water_dist[idx] <= 1u) ||
                    (c == 0u || r == 0u || c + 1u == cols_ || r + 1u == rows_);
                if (pinned_zero) {
                    sim_elev_tiles_[idx] = 0.0f;
                } else {
                    const size_t cs = static_cast<size_t>(c);
                    // Vary the rounding radius only at steep changes. The
                    // CPU ground query and GPU mesh consume the same result.
                    const float mid = tmp[rc + cs];
                    const float bend = tmp[ru + cs] + tmp[rd + cs] - 2.0f * mid;
                    const float horizontal = mid - sim_elev_tiles_[idx];
                    float height = mid + 0.25f * bend;
                    if (std::abs(horizontal) + std::abs(bend) > 0.24f) {
                        const float variation = sim::canyon_rim::value_noise(
                            static_cast<float>(c) * 0.73f, static_cast<float>(r) * 0.73f, 31) - 0.5f;
                        height += variation * (0.14f * bend - 0.36f * horizontal);
                    }
                    sim_elev_tiles_[idx] = height;
                }
            }
        }
    }
    for (const HillPad& hp : hill_pads) {
        for (int32_t dy = -1; dy <= 4; ++dy) {
            for (int32_t dx = -1; dx <= 4; ++dx) {
                const int32_t gx = hp.bx + dx;
                const int32_t gy = hp.by + dy;
                if (gx <= 0 || gy <= 0 || gx + 1 >= static_cast<int32_t>(cols_) || gy + 1 >= static_cast<int32_t>(rows_)) continue;
                const size_t idx = static_cast<size_t>(gy) * static_cast<size_t>(cols_) + static_cast<size_t>(gx);
                if (water_dist[idx] <= 1u) continue;
                const bool inner = (dx >= 0 && dx <= 3 && dy >= 0 && dy <= 3);
                const float w = inner ? 1.0f : 0.45f;
                sim_elev_tiles_[idx] = sim_elev_tiles_[idx] * (1.0f - w) + hp.h * w;
            }
        }
    }

    // Encode [0..4.5] world tiles as linear 16-bit R+G RGBA8 (GL_LINEAR is algebraically exact on R*65280 + G*255).
    elev_rgba_.resize(total * 4u);
    for (size_t i = 0u; i < total; ++i) {
        const float norm = std::clamp(sim_elev_tiles_[i] / kElevTexRange, 0.0f, 1.0f);
        const uint32_t q16 = static_cast<uint32_t>(std::lround(norm * 65535.0f));
        elev_rgba_[i * 4u + 0u] = static_cast<uint8_t>((q16 >> 8u) & 0xFFu);
        elev_rgba_[i * 4u + 1u] = static_cast<uint8_t>(q16 & 0xFFu);
        elev_rgba_[i * 4u + 2u] = 0u;
        elev_rgba_[i * 4u + 3u] = 255u;
    }

    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, elev_tex_);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8),
                     static_cast<gl::GLsizei>(cols_), static_cast<gl::GLsizei>(rows_), 0,
                     gl::kRgba, gl::kUnsignedByte, elev_rgba_.data());
    gl::bind_texture(gl::kTexture2D, 0u);
    has_sim_elevation_ = true;
    elev_uploaded_ = true;
#if !defined(__EMSCRIPTEN__)
    ++height_revision_;
#endif
}

void TerrainRenderer3D::bake_chunk_into_slot(int32_t cx, int32_t cy, int32_t slot) {
    constexpr int32_t kScratchSize = kChunkTexSize + 2 * kChunkPpt;
    constexpr float kScratchTiles = static_cast<float>(kScratchSize) / static_cast<float>(kChunkPpt);
#if !defined(__EMSCRIPTEN__)
    if (!height_ready_.empty()) height_ready_[static_cast<size_t>(slot)] = false;
#endif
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

    // Pass 3: Vertical Gaussian blur + water contour shaping from interior of scratch_b_ into mask_array_ layer `slot`
    gl::viewport(0, 0, kChunkTexSize, kChunkTexSize);
    gl::framebuffer_texture_layer(gl::kFramebuffer, gl::kColorAttachment0, mask_array_, 0, slot);
    const float crop_scale = static_cast<float>(kChunkTexSize) / static_cast<float>(kScratchSize);
    const float crop_bias = static_cast<float>(kChunkPpt) * inv_s;  // skip the outer 1-tile blur margin
    blur_prog_.set_vec2("u_uvScale", crop_scale, crop_scale);
    blur_prog_.set_vec2("u_uvBias", crop_bias, crop_bias);
    blur_prog_.set_vec2("u_step", 0.0f, inv_s);
    blur_prog_.set_vec2("u_worldMin", origin_x - kTotalHalo, origin_y - kTotalHalo);
    blur_prog_.set_float("u_span", kScratchTiles);
    blur_prog_.set_int("u_final", 1);
    gl::bind_texture(gl::kTexture2D, scratch_b_);
    gl::draw_arrays(gl::kTriangles, 0, 3);

#if defined(__EMSCRIPTEN__)
    // Pass 4 (WebGL2 only): Pre-bake static chunk land albedo (RGB = sqrt(albedo)) + roughness/water cutout (A)
    // into baked_land_array_ layer `slot` so per-frame TERRAIN_PASS_LAND needs only 1 texture fetch.
    if (baked_land_array_ != 0u && land_bake_prog_) {
        gl::viewport(0, 0, kBakedLandTexSize, kBakedLandTexSize);
        gl::framebuffer_texture_layer(gl::kFramebuffer, gl::kColorAttachment0, baked_land_array_, 0, slot);
        land_bake_prog_.use();
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, map_tex_);
        gl::active_texture(gl::kTexture1);
        gl::bind_texture(gl::kTexture2DArray, mask_array_);
        gl::active_texture(gl::kTexture2);
        gl::bind_texture(gl::kTexture2D, noise_tex_);
        gl::active_texture(gl::kTexture3);
        gl::bind_texture(gl::kTexture2DArray, detail_lut_tex_);
        land_bake_prog_.set_vec2("u_mapSize", static_cast<float>(cols_), static_cast<float>(rows_));
        land_bake_prog_.set_vec2("u_chunkOrigin", origin_x, origin_y);
        land_bake_prog_.set_float("u_chunkHalo", static_cast<float>(kChunkHalo));
        land_bake_prog_.set_float("u_chunkSpan", static_cast<float>(kChunkTiles + kChunkHalo * 2));
        land_bake_prog_.set_float("u_chunkLayer", static_cast<float>(slot));
        gl::draw_arrays(gl::kTriangles, 0, 3);
        // Unbind mask_array_ before any subsequent chunk bake attaches mask_array_ to mask_fbo_ (prevents WebGL2 feedback loop).
        gl::active_texture(gl::kTexture1);
        gl::bind_texture(gl::kTexture2DArray, 0u);
        gl::active_texture(gl::kTexture3);
        gl::bind_texture(gl::kTexture2DArray, 0u);
        gl::active_texture(gl::kTexture0);
        generate_baked_land_layer_mips(slot);
    }
#endif

    gl::bind_vertex_array(0u);
}

const char* TerrainRenderer3D::land_mip_fs_source() noexcept {
    return R"GLSL(
in vec2 v_uv;
uniform sampler2DArray u_tex;
uniform float u_layer;
uniform float u_srcLevel;
out vec4 fragColor;
void main() {
    fragColor = textureLod(u_tex, vec3(v_uv, u_layer), u_srcLevel);
}
)GLSL";
}

#if defined(__EMSCRIPTEN__)
void TerrainRenderer3D::generate_baked_land_layer_mips(int32_t slot) {
    if (baked_land_array_ == 0u || !land_mip_prog_) return;
    land_mip_prog_.use();
    land_mip_prog_.set_float("u_layer", static_cast<float>(slot));
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2DArray, baked_land_array_);
    int32_t mip_size = kBakedLandTexSize >> 1;
    int32_t max_level = 0;
    for (int32_t level = 1; mip_size >= 1; ++level, mip_size >>= 1) {
        max_level = level;
        gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureBaseLevel, level - 1);
        gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMaxLevel, level - 1);
        gl::framebuffer_texture_layer(gl::kFramebuffer, gl::kColorAttachment0, baked_land_array_, level, slot);
        gl::viewport(0, 0, mip_size, mip_size);
        land_mip_prog_.set_float("u_srcLevel", static_cast<float>(level - 1));
        gl::draw_arrays(gl::kTriangles, 0, 3);
    }
    gl::framebuffer_texture_layer(gl::kFramebuffer, gl::kColorAttachment0, 0u, 0, 0);
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureBaseLevel, 0);
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMaxLevel, max_level);
    gl::bind_texture(gl::kTexture2DArray, 0u);
}
#endif

#if !defined(__EMSCRIPTEN__)
#include "terrain_3d_hyperrealism.inc"
#endif
TerrainRenderer3D::ChunkRange TerrainRenderer3D::visible_chunk_bounds(
    float min_tx, float max_tx, float min_tz, float max_tz, int32_t chunks_x, int32_t chunks_y) noexcept {
    const auto chunk = [](float coord, int32_t count) {
        const auto index = static_cast<int32_t>(std::floor(coord / static_cast<float>(kChunkTiles)));
        return std::clamp(index, 0, std::max(0, count - 1));
    };
    return {chunk(min_tx - kChunkCullMarginX, chunks_x), chunk(max_tx + kChunkCullMarginX, chunks_x),
            chunk(min_tz - kChunkCullMarginNorth, chunks_y), chunk(max_tz + kChunkCullMarginSouth, chunks_y)};
}

void TerrainRenderer3D::prepare_visible_chunks(float min_tx, float max_tx, float min_tz, float max_tz,
                                               uint64_t frame_id, gl::GLuint restore_fbo, bool hyperrealism) {
    visible_chunks_.clear();
    last_chunks_baked_ = 0u;
    if (cols_ == 0u || rows_ == 0u || mask_slots_allocated_ <= 0) return;

    const int32_t chunks_x = std::max<int32_t>(1, (static_cast<int32_t>(cols_) + kChunkTiles - 1) / kChunkTiles);
    const int32_t chunks_y = std::max<int32_t>(1, (static_cast<int32_t>(rows_) + kChunkTiles - 1) / kChunkTiles);
    const auto [cx0, cx1, cy0, cy1] = visible_chunk_bounds(min_tx, max_tx, min_tz, max_tz, chunks_x, chunks_y);

    bool baked_any = false;
    if (prebake_pending_) {
        prebake_pending_ = false;
        const int32_t total_chunks = chunks_x * chunks_y;
        if (total_chunks <= kPrebakeMaxChunks && total_chunks <= mask_slots_allocated_) {
            int32_t slot = 0;
            for (int32_t cy = 0; cy < chunks_y; ++cy) {
                for (int32_t cx = 0; cx < chunks_x; ++cx) {
                    bake_chunk_into_slot(cx, cy, slot);
                    lru_[static_cast<size_t>(slot)].cx = cx;
                    lru_[static_cast<size_t>(slot)].cy = cy;
                    lru_[static_cast<size_t>(slot)].last_used = frame_id;
                    ++slot;
                    ++last_chunks_baked_;
                }
            }
            baked_any = true;
        }
    }

    auto find_cached = [&](int32_t cx, int32_t cy) -> int32_t {
        for (int32_t s = 0; s < mask_slots_allocated_; ++s) {
            const ChunkSlot& cs = lru_[static_cast<size_t>(s)];
            if (cs.cx == cx && cs.cy == cy) return s;
        }
        return -1;
    };
    auto find_evict_slot = [&]() -> int32_t {
        int32_t oldest_slot = -1;
        uint64_t oldest_frame = UINT64_MAX;
        for (int32_t s = 0; s < mask_slots_allocated_; ++s) {
            const ChunkSlot& cs = lru_[static_cast<size_t>(s)];
            if (cs.cx < 0) return s;
            if (cs.last_used == frame_id) continue;
            if (cs.last_used < oldest_frame) {
                oldest_frame = cs.last_used;
                oldest_slot = s;
            }
        }
        return oldest_slot;
    };

    // If padding alone would exhaust the array, give actual viewport intersections priority.
    const bool over_capacity = (cx1 - cx0 + 1) * (cy1 - cy0 + 1) > mask_slots_allocated_;

    // 1. Touch all already-cached visible chunks first so none are evicted during this frame's bakes.
    struct PendingChunk { int32_t cx; int32_t cy; float dist2; };
    std::vector<PendingChunk> missing_visible;
    const float center_cx = 0.5f * (min_tx + max_tx) / static_cast<float>(kChunkTiles);
    const float center_cy = 0.5f * (min_tz + max_tz) / static_cast<float>(kChunkTiles);
    for (int32_t cy = cy0; cy <= cy1; ++cy) {
        for (int32_t cx = cx0; cx <= cx1; ++cx) {
            if (over_capacity &&
                (static_cast<float>((cx + 1) * kChunkTiles) <= min_tx || static_cast<float>(cx * kChunkTiles) >= max_tx ||
                 static_cast<float>((cy + 1) * kChunkTiles) <= min_tz || static_cast<float>(cy * kChunkTiles) >= max_tz)) {
                continue;
            }
            const int32_t found = find_cached(cx, cy);
            if (found >= 0) {
                lru_[static_cast<size_t>(found)].last_used = frame_id;
                visible_chunks_.push_back(VisibleChunk{cx, cy, found});
            } else {
                const float dx = (static_cast<float>(cx) + 0.5f) - center_cx;
                const float dy = (static_cast<float>(cy) + 0.5f) - center_cy;
                missing_visible.push_back(PendingChunk{cx, cy, dx * dx + dy * dy});
            }
        }
    }

    // 2. Fill all available slots immediately, without overwriting chunks queued for this draw.
    int32_t bakes_this_frame = 0;
    if (!missing_visible.empty()) {
        std::sort(missing_visible.begin(), missing_visible.end(),
                  [](const PendingChunk& a, const PendingChunk& b) { return a.dist2 < b.dist2; });
        for (const PendingChunk& pc : missing_visible) {
            const int32_t slot = find_evict_slot();
            if (slot < 0) break;
            bake_chunk_into_slot(pc.cx, pc.cy, slot);
            lru_[static_cast<size_t>(slot)].cx = pc.cx;
            lru_[static_cast<size_t>(slot)].cy = pc.cy;
            lru_[static_cast<size_t>(slot)].last_used = frame_id;
            visible_chunks_.push_back(VisibleChunk{pc.cx, pc.cy, slot});
            baked_any = true;
            ++bakes_this_frame;
            ++last_chunks_baked_;
        }
    }

    // 3. If bake budget remains, prebake a 1-chunk ring ahead of the camera (never evicting visible chunks).
    if (bakes_this_frame < kMaxChunkBakesPerFrame) {
        const int32_t rx0 = std::max<int32_t>(0, cx0 - 1);
        const int32_t rx1 = std::min<int32_t>(chunks_x - 1, cx1 + 1);
        const int32_t ry0 = std::max<int32_t>(0, cy0 - 1);
        const int32_t ry1 = std::min<int32_t>(chunks_y - 1, cy1 + 1);
        for (int32_t ry = ry0; ry <= ry1 && bakes_this_frame < kMaxChunkBakesPerFrame; ++ry) {
            for (int32_t rx = rx0; rx <= rx1 && bakes_this_frame < kMaxChunkBakesPerFrame; ++rx) {
                if (rx >= cx0 && rx <= cx1 && ry >= cy0 && ry <= cy1) continue;
                if (find_cached(rx, ry) >= 0) continue;
                const int32_t slot = find_evict_slot();
                if (slot < 0) break;
                bake_chunk_into_slot(rx, ry, slot);
                lru_[static_cast<size_t>(slot)].cx = rx;
                lru_[static_cast<size_t>(slot)].cy = ry;
                lru_[static_cast<size_t>(slot)].last_used = (frame_id > 0u) ? (frame_id - 1u) : 0u;
                baked_any = true;
                ++bakes_this_frame;
                ++last_chunks_baked_;
            }
        }
    }

#if defined(__EMSCRIPTEN__)
    (void)hyperrealism;
    hyperrealism_active_ = false;
#else
    hyperrealism_active_ = hyperrealism;
    if (hyperrealism && prepare_hyper_heights()) baked_any = true;
#endif
    if (baked_any) {
#if defined(__EMSCRIPTEN__)
        gl::framebuffer_texture_layer(gl::kFramebuffer, gl::kColorAttachment0, 0u, 0, 0);
#endif
        gl::bind_framebuffer(gl::kFramebuffer, restore_fbo);
    }

    // Build and upload land + water-bearing chunk instance lists ONCE per frame (exact-size stream orphan, zero pass stalls!)
    chunk_instances_.clear();
    water_chunk_instances_.clear();
    chunk_instances_.reserve(visible_chunks_.size());
    for (const VisibleChunk& vc : visible_chunks_) {
        const float ox = static_cast<float>(vc.cx * kChunkTiles);
        const float oy = static_cast<float>(vc.cy * kChunkTiles);
        const float sw = std::min<float>(static_cast<float>(kChunkTiles), static_cast<float>(cols_) - ox);
        const float sh = std::min<float>(static_cast<float>(kChunkTiles), static_cast<float>(rows_) - oy);
        if (sw <= 0.0f || sh <= 0.0f) continue;
        const float slot_f = static_cast<float>(vc.slot);
        if (chunk_instances_.size() < static_cast<size_t>(mask_slots_allocated_)) {
            chunk_instances_.push_back(ChunkInstance{ox, oy, sw, sh, slot_f, ox, oy});
        }
        if (chunks_x_ > 0 && vc.cx >= 0 && vc.cx < chunks_x_ && vc.cy >= 0 && vc.cy < chunks_y_) {
            const auto& spans = chunk_water_spans_[static_cast<size_t>(vc.cy) * static_cast<size_t>(chunks_x_) + static_cast<size_t>(vc.cx)];
            for (const WaterSpan& sp : spans) {
                if (sp.ox + sp.sw < min_tx - 3.0f || sp.ox > max_tx + 3.0f ||
                    sp.oy + sp.sh < min_tz - 3.5f || sp.oy > max_tz + 4.5f) {
                    continue;
                }
                water_chunk_instances_.push_back(ChunkInstance{sp.ox, sp.oy, sp.sw, sp.sh, slot_f, ox, oy});
            }
        }
    }
    if (!chunk_instances_.empty()) {
        gl::bind_buffer(gl::kArrayBuffer, chunk_inst_vbo_);
        const size_t bytes = chunk_instances_.size() * sizeof(ChunkInstance);
        // Orphan once per frame with GL_STREAM_DRAW (<= ~1 KiB) so ANGLE/D3D11 never stalls on
        // offset-0 glBufferSubData against the prior frame's terrain pass.
        chunk_inst_vbo_cap_ = std::max(chunk_inst_vbo_cap_, chunk_instances_.size());
        gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(bytes), chunk_instances_.data(), gl::kStreamDraw);
    }
    if (!water_chunk_instances_.empty()) {
        gl::bind_buffer(gl::kArrayBuffer, water_chunk_inst_vbo_);
        const size_t bytes = water_chunk_instances_.size() * sizeof(ChunkInstance);
        water_chunk_inst_vbo_cap_ = std::max(water_chunk_inst_vbo_cap_, water_chunk_instances_.size());
        gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(bytes), water_chunk_instances_.data(), gl::kStreamDraw);
    }
    gl::bind_buffer(gl::kArrayBuffer, 0u);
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
                                      const std::vector<WaterRipple>& ripples,
                                      const TerrainFlyoverParams* flyover,
                                      int quality,
                                      gl::GLuint shadow_dyn_tex,
                                      float shadow_dyn_texel,
                                      bool use_shadow_dyn,
                                      bool hyperrealism,
                                      bool has_photo_tex,
                                      bool has_hdri) {
#if !defined(__EMSCRIPTEN__)
    if (hyperrealism && pass == 1) return 0u;
#else
    hyperrealism = false;
#endif
    const int clamped_quality = std::clamp(quality, 0, 3);
#if defined(__EMSCRIPTEN__)
    GlShaderProgram& prog = (pass == 0)
        ? ((clamped_quality >= 2 && land_prog_full_) ? land_prog_full_ : land_prog_)
        : (pass == 1 ? bed_prog_ : water_prog_);
#else
    const bool use_hyper_fast = hyperrealism && has_photo_tex && (lighting.snow_params[0] <= 0.001f) && hyper_land_prog_;
    GlShaderProgram& prog = (pass == 0)
        ? (use_hyper_fast ? hyper_land_prog_ : land_prog_)
        : (pass == 1 ? bed_prog_ : water_prog_);
#endif
    if (visible_chunks_.empty() || !prog) return 0u;
    if (pass != 0 && water_chunk_instances_.empty()) return 0u;

    uint32_t draws = 0u;
    const float y_off = (pass == 0) ? 0.0f : (pass == 1 ? -1.35f : (hyperrealism ? kHyperWaterY : 0.004f));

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

    const gl::GLuint fog_bind_tex = fog_tex_ != 0u ? fog_tex_ : atlas_tex_;
    prog.use();
    gl::active_texture(gl::kTexture0); gl::bind_texture(gl::kTexture2D, atlas_tex_);
    gl::active_texture(gl::kTexture1); gl::bind_texture(gl::kTexture2D, map_tex_);
    gl::active_texture(gl::kTexture2); gl::bind_texture(gl::kTexture2DArray, mask_array_);
    gl::active_texture(gl::kTexture3); gl::bind_texture(gl::kTexture2D, shadow_tex);
    gl::active_texture(gl::kTexture4); gl::bind_texture(gl::kTexture2D, fog_bind_tex);
    gl::active_texture(gl::kTexture5); gl::bind_texture(gl::kTexture2D, noise_tex_ != 0u ? noise_tex_ : atlas_tex_);
    gl::active_texture(gl::kTexture6); gl::bind_texture(gl::kTexture2DArray, detail_lut_tex_ != 0u ? detail_lut_tex_ : mask_array_);
    const gl::GLuint elev_bind_tex = elev_tex_ != 0u ? elev_tex_ : atlas_tex_;
#if defined(__EMSCRIPTEN__)
    if (pass == 0 && baked_land_array_ != 0u) {
        gl::active_texture(gl::kTexture7); gl::bind_texture(gl::kTexture2DArray, baked_land_array_);
    }
    gl::active_texture(gl::kTexture8);
    gl::bind_texture(gl::kTexture2D, shadow_dyn_tex != 0u ? shadow_dyn_tex : shadow_tex);
    gl::active_texture(gl::kTexture0 + 9u);
    gl::bind_texture(gl::kTexture2D, elev_bind_tex);
    prog.set_float("u_shadowDynTexel", shadow_dyn_texel);
    prog.set_int("u_useShadowDynMap", (use_shadow_dyn && shadow_dyn_tex != 0u) ? 1 : 0);
#else
    (void)shadow_dyn_tex;
    (void)shadow_dyn_texel;
    (void)use_shadow_dyn;
    gl::active_texture(gl::kTexture0 + 12u);
    gl::bind_texture(gl::kTexture2D, elev_bind_tex);
#endif
    prog.set_int("u_hasSimElev", canyon_ ? (volcano_ ? 3 : 2) : (has_sim_elevation_ ? 1 : 0));
    prog.set_vec2("u_mapSizeVs", static_cast<float>(cols_), static_cast<float>(rows_));

    prog.set_mat4("u_viewProj", view_proj);
    prog.set_mat4("u_lightViewProj", light_view_proj);
    prog.set_float("u_yOffset", y_off);
    prog.set_int("u_useShadowMap", (use_shadow && shadow_tex != 0u) ? 1 : 0);
    prog.set_int("u_hyperrealism", hyperrealism ? 1 : 0);
#if !defined(__EMSCRIPTEN__)
    prog.set_int("u_heightArray", 11);
    prog.set_float("u_waterY", kHyperWaterY);
    if (hyperrealism) {
        gl::active_texture(gl::kTexture0 + 11u);
        gl::bind_texture(gl::kTexture2DArray, height_array_);
    }
    prog.set_int("u_hdriTex", 7);
    prog.set_int("u_photoAlbedoArr", 8);
    prog.set_int("u_photoNormalArr", 9);
    prog.set_int("u_photoRhArr", 10);
    prog.set_int("u_hasHdri", (hyperrealism && has_hdri) ? 1 : 0);
    prog.set_int("u_hasPhotoTex", (hyperrealism && has_photo_tex) ? 1 : 0);
#else
    (void)has_photo_tex;
    (void)has_hdri;
#endif
    prog.set_int("u_quality", clamped_quality);
    prog.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
    prog.set_int("u_pbrFloor", 1);
    prog.set_vec2("u_mapSize", static_cast<float>(cols_), static_cast<float>(rows_));
    prog.set_float("u_chunkHalo", static_cast<float>(kChunkHalo));
    prog.set_float("u_chunkSpan", static_cast<float>(kChunkTiles + kChunkHalo * 2));
    prog.set_float("u_gridAlpha", lighting.grid_alpha);
    prog.set_float("u_shadowStrength", lighting.shadow_strength);
    prog.set_float("u_shadowSoftness", lighting.shadow_softness);
    prog.set_float("u_time", time_sec);
    prog.set_float("u_shadowTexel", shadow_texel);
    const bool fly_on = (flyover != nullptr && flyover->active);
    const float fly_cam[3]{fly_on ? flyover->camera_pos[0] : 0.0f, fly_on ? flyover->camera_pos[1] : 10.0f, fly_on ? flyover->camera_pos[2] : 0.0f};
    const float fly_fog[4]{fly_on ? flyover->fog_color[0] : 0.0f, fly_on ? flyover->fog_color[1] : 0.0f, fly_on ? flyover->fog_color[2] : 0.0f, fly_on ? 1.0f : 0.0f};
    const float fly_dist[3]{fly_on ? flyover->fog_start : 18.0f, fly_on ? flyover->fog_end : 48.0f, fly_on ? flyover->edge_fade_tiles : 5.5f};
    prog.set_int("u_isOrtho", fly_on ? 0 : 1);
    prog.set_vec3("u_cameraPos", fly_cam);
    prog.set_vec4("u_flyoverFog", fly_fog);
    prog.set_vec3("u_flyoverFogDist", fly_dist);
    prog.set_vec3("u_viewDir", view_dir);
    prog.set_vec3("u_keyDir", lighting.key_dir);       prog.set_vec3("u_fillDir", lighting.fill_dir);
    prog.set_vec3("u_keyColor", lighting.key_color);   prog.set_vec3("u_fillColor", lighting.fill_color);
    prog.set_vec3("u_skyColor", lighting.sky_color);   prog.set_vec3("u_groundColor", lighting.ground_color);
    prog.set_vec3("u_gridColor", lighting.grid_color); prog.set_vec4("u_lightMix", lighting.light_mix);
    prog.set_vec4("u_stormParams", lighting.storm_params);
    prog.set_vec4("u_snowParams", lighting.snow_params);

    if (pass != 1) {
        float glw_data[32] = {}, glw_col[24] = {};
        const int glw_count = static_cast<int>(std::min<size_t>(glows.size(), 8u));
        for (int i = 0; i < glw_count; ++i) {
            const TerrainGlow& g = glows[static_cast<size_t>(i)];
            glw_data[i * 4 + 0] = g.x; glw_data[i * 4 + 1] = g.z; glw_data[i * 4 + 2] = g.radius; glw_data[i * 4 + 3] = g.intensity;
            glw_col[i * 3 + 0] = g.r;  glw_col[i * 3 + 1] = g.g;  glw_col[i * 3 + 2] = g.b;
        }
        prog.set_vec4_array("u_glows[0]", 8, glw_data);
        prog.set_vec3_array("u_glowColors[0]", 8, glw_col);
        prog.set_int("u_glowCount", glw_count);
    }

    if (pass == 2) {
        float rip_data[32] = {};
        const int rip_count = static_cast<int>(std::min<size_t>(ripples.size(), 8u));
        for (int i = 0; i < rip_count; ++i) {
            const WaterRipple& r = ripples[static_cast<size_t>(i)];
            rip_data[i * 4 + 0] = r.x; rip_data[i * 4 + 1] = r.z; rip_data[i * 4 + 2] = r.phase; rip_data[i * 4 + 3] = r.radius;
        }
        prog.set_vec4_array("u_ripples[0]", 8, rip_data);
        prog.set_int("u_rippleCount", rip_count);
    }

    const auto& active_chunks = (pass == 0) ? chunk_instances_ : water_chunk_instances_;
    if (!active_chunks.empty()) {
        const bool use_subdiv_grid = (hyperrealism || (pass == 0 && has_sim_elevation_)) &&
                                     hyper_grid_vao_ != 0u && hyper_grid_index_count_ > 0u;
        if (use_subdiv_grid) {
            gl::bind_vertex_array((pass == 0) ? hyper_grid_vao_ : water_grid_vao_);
            gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(hyper_grid_index_count_),
                                        gl::kUnsignedInt, nullptr, static_cast<gl::GLsizei>(active_chunks.size()));
        } else {
            gl::bind_vertex_array((pass == 0) ? quad_vao_ : water_quad_vao_);
            gl::draw_arrays_instanced(gl::kTriangles, 0, 6, static_cast<gl::GLsizei>(active_chunks.size()));
        }
        ++draws;
    }

    // Crisp 3D sloped earthen shoreline banks around recessed water basins (1 single draw call)
    if (pass == 1 && bank_vao_ != 0u && bank_index_count_ > 0u && bank_prog_) {
        gl::disable(gl::kCullFace);
        bank_prog_.use();
        bank_prog_.set_mat4("u_viewProj", view_proj);
        bank_prog_.set_vec2("u_mapSize", static_cast<float>(cols_), static_cast<float>(rows_));
        bank_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        bank_prog_.set_int("u_hyperrealism", hyperrealism ? 1 : 0);
        bank_prog_.set_int("u_quality", clamped_quality);
        bank_prog_.set_float("u_time", time_sec);
        bank_prog_.set_vec3("u_cameraPos", fly_cam); bank_prog_.set_vec4("u_flyoverFog", fly_fog); bank_prog_.set_vec3("u_flyoverFogDist", fly_dist);
        bank_prog_.set_vec3("u_keyDir", lighting.key_dir);     bank_prog_.set_vec3("u_fillDir", lighting.fill_dir);
        bank_prog_.set_vec3("u_keyColor", lighting.key_color); bank_prog_.set_vec3("u_fillColor", lighting.fill_color);
        bank_prog_.set_vec3("u_skyColor", lighting.sky_color); bank_prog_.set_vec4("u_lightMix", lighting.light_mix);
        bank_prog_.set_vec4("u_snowParams", lighting.snow_params);
        gl::bind_vertex_array(bank_vao_);
        gl::draw_elements(gl::kTriangles, static_cast<gl::GLsizei>(bank_index_count_), gl::kUnsignedInt, nullptr);
        ++draws;
    }

    // South-edge pond basin seal at Z = rows (prevents oblique 53 deg view from peeking under south-border ponds)
    if (pass == 1 && has_south_water_ && basin_prog_) {
        gl::disable(gl::kCullFace);
        basin_prog_.use();
        basin_prog_.set_mat4("u_viewProj", view_proj);
        basin_prog_.set_vec2("u_mapSize", static_cast<float>(cols_), static_cast<float>(rows_));
        basin_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
        gl::bind_vertex_array(quad_vao_);
        gl::draw_arrays(gl::kTriangles, 0, 6);
        ++draws;
    }

    gl::bind_vertex_array(0u);
    if (pass == 2) { gl::depth_func(gl::kLess); gl::depth_mask(gl::kTrue); }
    return draws;
}

float TerrainRenderer3D::sample_sim_elevation(float wx, float wz) const noexcept {
    if (!has_sim_elevation_ || cols_ == 0u || rows_ == 0u ||
        sim_elev_tiles_.size() != static_cast<size_t>(cols_) * static_cast<size_t>(rows_)) {
        return 0.0f;
    }
    if (canyon_) {
        for (const auto& p : decks_) {
            const float x = wx - static_cast<float>(p.x256) / 256.0f;
            const float z = wz - static_cast<float>(p.row);
            if (x >= 0 && x < static_cast<float>(sim::MovingPlatform::width) && z >= 0 && z < static_cast<float>(sim::MovingPlatform::depth)) return 3.912f;
        }
        const int edge = sim::MovingPlatform::bank(static_cast<int>(wz));
        return wx < static_cast<float>(edge) || wx >= static_cast<float>(44 - edge) ? 3.912f : 0.0f;
    }
    const float max_x = static_cast<float>(cols_ - 1u);
    const float max_z = static_cast<float>(rows_ - 1u);
    const float fx = std::clamp(wx - 0.5f, 0.0f, max_x);
    const float fz = std::clamp(wz - 0.5f, 0.0f, max_z);
    const uint32_t x0 = static_cast<uint32_t>(fx);
    const uint32_t z0 = static_cast<uint32_t>(fz);
    const uint32_t x1 = std::min(x0 + 1u, cols_ - 1u);
    const uint32_t z1 = std::min(z0 + 1u, rows_ - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    const size_t r0 = static_cast<size_t>(z0) * static_cast<size_t>(cols_);
    const size_t r1 = static_cast<size_t>(z1) * static_cast<size_t>(cols_);
    const float h00 = sim_elev_tiles_[r0 + static_cast<size_t>(x0)];
    const float h10 = sim_elev_tiles_[r0 + static_cast<size_t>(x1)];
    const float h01 = sim_elev_tiles_[r1 + static_cast<size_t>(x0)];
    const float h11 = sim_elev_tiles_[r1 + static_cast<size_t>(x1)];
    return (h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz) +
           (h01 * (1.0f - tx) + h11 * tx) * tz;
}

float TerrainRenderer3D::sample_hyper_height(float wx, float wz) const noexcept {
    if (cols_ == 0u || rows_ == 0u || map_rgba_.empty()) return 0.0f;
    const float sim_h = sample_sim_elevation(wx, wz);
    if (canyon_) return sim_h;
#if !defined(__EMSCRIPTEN__)
    if (!hyperrealism_active_ || heights_.empty()) return sim_h;
    const int cx = std::clamp(static_cast<int>(wx) / kChunkTiles, 0, chunks_x_ - 1);
    const int cz = std::clamp(static_cast<int>(wz) / kChunkTiles, 0, chunks_y_ - 1);
    const auto& h = heights_[static_cast<size_t>(cz * chunks_x_ + cx)];
    if (h.empty()) return sim_h;
    auto coordinate = [](float p, int chunk, uint32_t extent) {
        const float origin = static_cast<float>(chunk * kChunkTiles);
        return 128.0f * std::clamp((p - origin) / std::min(32.0f, static_cast<float>(extent) - origin), 0.0f, 1.0f);
    };
    const float x = coordinate(wx, cx, cols_);
    const float z = coordinate(wz, cz, rows_);
    const size_t i = (static_cast<size_t>(z) + 1u) * 131u + static_cast<size_t>(x) + 1u;
    const float fx = x - std::floor(x);
    const float fz = z - std::floor(z);
    // Same diagonal as the index buffer, including shortened map-edge chunks.
    const float base_h = h[i] + std::min(fx, fz) * (h[i + 132u] - h[i])
                       + std::abs(fx - fz) * (h[i + (fx > fz ? 1u : 131u)] - h[i]);
    return base_h + sim_h;
#else
    return sim_h;
#endif
}

void TerrainRenderer3D::sample_slope_gradient(float wx, float wz, float& dh_dx, float& dh_dz) const noexcept {
    if (!has_sim_elevation_ && !hyperrealism_active_) {
        dh_dx = 0.0f;
        dh_dz = 0.0f;
        return;
    }
    constexpr float kEps = 0.35f;
    const float hL = sample_hyper_height(wx - kEps, wz);
    const float hR = sample_hyper_height(wx + kEps, wz);
    const float hU = sample_hyper_height(wx, wz - kEps);
    const float hD = sample_hyper_height(wx, wz + kEps);
    dh_dx = (hR - hL) * (0.5f / kEps);
    dh_dz = (hD - hU) * (0.5f / kEps);
}

const char* TerrainRenderer3D::ground_fs_source() noexcept {
    return tileGroundFs();
}
const char* TerrainRenderer3D::pond_bank_fs_source() noexcept { return pondBankFs(); }
const char* TerrainRenderer3D::land_bake_fs_source() noexcept { return landBakeFs(); }
const char* TerrainRenderer3D::mask_quad_vs_source() noexcept { return kMaskQuadVs; }

}  // namespace ants::app::render3d
