// Desktop height cache. Included in the terrain renderer namespace.
void TerrainRenderer3D::poll_hyper_height_readbacks() {
    constexpr size_t kSide = 131;
    for (size_t i = 0; i < height_readbacks_.size();) {
        HeightReadback& rb = height_readbacks_[i];
        if (rb.sync != nullptr && !gl::fence_signaled(rb.sync)) { ++i; continue; }
        if (rb.epoch == height_epoch_ && rb.heights_idx < heights_.size()) {
            auto& samples = heights_[rb.heights_idx];
            samples.resize(kSide * kSide);
            gl::bind_buffer(gl::kPixelPackBuffer, rb.pbo);
            gl::get_buffer_sub_data(gl::kPixelPackBuffer, 0, static_cast<gl::GLsizeiptr>(kSide * kSide * sizeof(float)),
                                    samples.data());
            gl::bind_buffer(gl::kPixelPackBuffer, 0u);
            ++height_revision_;
        }
        if (rb.sync != nullptr) gl::delete_sync(rb.sync);
        if (rb.pbo != 0u) gl::delete_buffers(1, &rb.pbo);
        height_readbacks_.erase(height_readbacks_.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void TerrainRenderer3D::drop_hyper_height_readbacks() noexcept {
    ++height_epoch_;
    if (gl::loaded()) {
        for (HeightReadback& rb : height_readbacks_) {
            if (rb.sync != nullptr) gl::delete_sync(rb.sync);
            if (rb.pbo != 0u) gl::delete_buffers(1, &rb.pbo);
        }
    }
    height_readbacks_.clear();
}

bool TerrainRenderer3D::prepare_hyper_heights() {
    if (!height_readbacks_.empty()) poll_hyper_height_readbacks();
    bool baked_any = false;
    // A one-vertex halo keeps central-difference normals continuous across chunks.
    constexpr int side = 131;
    if (height_array_ == 0u || height_ready_.size() != lru_.size()) {
        if (height_array_ != 0u) gl::delete_textures(1, &height_array_);
        gl::gen_textures(1, &height_array_);
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2DArray, height_array_);
        gl::tex_image_3d(gl::kTexture2DArray, 0, static_cast<gl::GLint>(gl::kRgba32f),
                         side, side, mask_slots_allocated_, 0, gl::kRgba, gl::kFloat, nullptr);
        gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
        height_ready_.assign(lru_.size(), false);
    }
    heights_.resize(static_cast<size_t>(chunks_x_) * static_cast<size_t>(chunks_y_));
    for (size_t i = 0; i < lru_.size(); ++i) {
        const auto& entry = lru_[i];
        if (entry.cx < 0 || entry.cy < 0 || height_ready_[i]) continue;
        gl::bind_framebuffer(gl::kFramebuffer, mask_fbo_);
        gl::framebuffer_texture_layer(gl::kFramebuffer, gl::kColorAttachment0, height_array_, 0, static_cast<int>(i));
        gl::viewport(0, 0, side, side);
        gl::disable(gl::kBlend);
        gl::disable(gl::kDepthTest);
        gl::disable(gl::kCullFace);
        gl::disable(gl::kScissorTest);
        gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
        gl::bind_vertex_array(empty_vao_);
        height_prog_.use();
        gl::active_texture(gl::kTexture0);
        gl::bind_texture(gl::kTexture2DArray, mask_array_);
        height_prog_.set_int("u_maskArray", 0);
        height_prog_.set_float("u_layer", static_cast<float>(i));
        const float ox = static_cast<float>(entry.cx * kChunkTiles);
        const float oz = static_cast<float>(entry.cy * kChunkTiles);
        height_prog_.set_vec2("u_origin", ox, oz);
        height_prog_.set_vec2("u_step", std::min(32.0f, static_cast<float>(cols_) - ox) / 128.0f,
                              std::min(32.0f, static_cast<float>(rows_) - oz) / 128.0f);
        gl::draw_arrays(gl::kTriangles, 0, 3);
        const size_t heights_idx = static_cast<size_t>(entry.cy * chunks_x_ + entry.cx);
        auto& samples = heights_[heights_idx];
        if (samples.empty()) {
            bool pending = false;
            for (const HeightReadback& rb : height_readbacks_) pending = pending || rb.heights_idx == heights_idx;
            if (!pending) {
                if (gl::async_readback_supported()) {
                    // Async: the read lands in a pixel-pack buffer; a fence tells us (without blocking) when to collect it.
                    HeightReadback rb{};
                    rb.heights_idx = heights_idx;
                    rb.epoch = height_epoch_;
                    gl::gen_buffers(1, &rb.pbo);
                    gl::bind_buffer(gl::kPixelPackBuffer, rb.pbo);
                    gl::buffer_data(gl::kPixelPackBuffer,
                                    static_cast<gl::GLsizeiptr>(static_cast<size_t>(side) * static_cast<size_t>(side) * sizeof(float)),
                                    nullptr, gl::kStreamRead);
                    gl::read_pixels(0, 0, side, side, gl::kRed, gl::kFloat, nullptr);
                    rb.sync = gl::fence_sync();
                    gl::bind_buffer(gl::kPixelPackBuffer, 0u);
                    height_readbacks_.push_back(rb);
                } else {
                    samples.resize(static_cast<size_t>(side) * static_cast<size_t>(side));
                    gl::read_pixels(0, 0, side, side, gl::kRed, gl::kFloat, samples.data());
                    ++height_revision_;
                }
            }
        }
        height_ready_[i] = true;
        baked_any = true;
    }
    return baked_any;
}
