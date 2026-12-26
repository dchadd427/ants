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
        elev_rgba_.resize(4u * (rim::kSegments + 1u));
        for (int i = 0; i <= rim::kSegments; ++i) {
            for (int side : {0, 1}) {
                const auto q = static_cast<uint32_t>(std::lround(rim::extent(i, side) * 256.0f));
                const auto offset = static_cast<size_t>(4 * i + 2 * side);
                elev_rgba_[offset] = static_cast<uint8_t>(q >> 8u);
                elev_rgba_[offset + 1u] = static_cast<uint8_t>(q & 255u);
            }
        }
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2D, elev_tex_);
        gl::pixel_store_i(gl::kUnpackAlignment, 1);
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), 1, rim::kSegments + 1, 0,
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
