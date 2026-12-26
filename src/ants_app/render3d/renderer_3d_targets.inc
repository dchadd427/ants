bool Renderer3D::ensure_scene_fbo(int32_t width, int32_t height) {
    if (width <= 0 || height <= 0 || !gl::loaded()) return false;
    if (scene_fbo_ != 0u && scene_color_tex_ != 0u && scene_depth_rbo_ != 0u &&
        scene_fbo_w_ == width && scene_fbo_h_ == height) {
        return true;
    }
    if (scene_fbo_failed_ && failed_scene_fbo_w_ == width && failed_scene_fbo_h_ == height) {
        return false;
    }

    destroy_scene_fbo();
    const gl::GLsizei w = static_cast<gl::GLsizei>(width);
    const gl::GLsizei h = static_cast<gl::GLsizei>(height);

    gl::gen_textures(1, &scene_color_tex_);
    gl::gen_renderbuffers(1, &scene_depth_rbo_);
    gl::gen_framebuffers(1, &scene_fbo_);
    if (scene_color_tex_ == 0u || scene_depth_rbo_ == 0u || scene_fbo_ == 0u) {
        destroy_scene_fbo();
        scene_fbo_failed_ = true;
        failed_scene_fbo_w_ = width;
        failed_scene_fbo_h_ = height;
        return false;
    }

    gl::bind_texture(gl::kTexture2D, scene_color_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), w, h, 0,
                     gl::kRgba, gl::kUnsignedByte, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_renderbuffer(gl::kRenderbuffer, scene_depth_rbo_);
    gl::renderbuffer_storage(gl::kRenderbuffer, gl::kDepthComponent24, w, h);
    gl::bind_renderbuffer(gl::kRenderbuffer, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, scene_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, scene_color_tex_, 0);
    gl::framebuffer_renderbuffer(gl::kFramebuffer, gl::kDepthAttachment, gl::kRenderbuffer, scene_depth_rbo_);
    const gl::GLenum color_buf = gl::kColorAttachment0;
    gl::draw_buffers(1, &color_buf);
    gl::read_buffer(gl::kColorAttachment0);
    const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);

    if (status != gl::kFramebufferComplete) {
        destroy_scene_fbo();
        scene_fbo_failed_ = true;
        failed_scene_fbo_w_ = width;
        failed_scene_fbo_h_ = height;
        return false;
    }

    scene_fbo_w_ = width;
    scene_fbo_h_ = height;
    scene_fbo_failed_ = false;
    failed_scene_fbo_w_ = 0;
    failed_scene_fbo_h_ = 0;
    return true;
}

void Renderer3D::destroy_scene_fbo() noexcept {
#if defined(__EMSCRIPTEN__)
    destroy_scene_fxaa_fbo();
#endif
    if (gl::loaded()) {
        if (scene_fbo_ != 0u) gl::delete_framebuffers(1, &scene_fbo_);
        if (scene_color_tex_ != 0u) gl::delete_textures(1, &scene_color_tex_);
        if (scene_depth_rbo_ != 0u) gl::delete_renderbuffers(1, &scene_depth_rbo_);
    }
    scene_fbo_ = 0u;
    scene_color_tex_ = 0u;
    scene_depth_rbo_ = 0u;
    scene_fbo_w_ = 0;
    scene_fbo_h_ = 0;
    scene_fbo_failed_ = false;
    failed_scene_fbo_w_ = 0;
    failed_scene_fbo_h_ = 0;
}

bool Renderer3D::ensure_scene_msaa_fbo(int32_t width, int32_t height, int32_t samples) {
    if (width <= 0 || height <= 0 || samples < 2 || !gl::loaded()) return false;
    if (scene_msaa_fbo_ != 0u && scene_msaa_color_rbo_ != 0u && scene_msaa_depth_rbo_ != 0u &&
        scene_msaa_resolve_fbo_ != 0u && scene_msaa_resolve_tex_ != 0u &&
        scene_msaa_fbo_w_ == width && scene_msaa_fbo_h_ == height && scene_msaa_fbo_samples_ == samples) {
        return true;
    }
    if (scene_msaa_fbo_failed_ && failed_scene_msaa_w_ == width &&
        failed_scene_msaa_h_ == height && failed_scene_msaa_samples_ == samples) {
        return false;
    }

    destroy_scene_msaa_fbo();
    while (gl::get_error() != gl::kNoError) {}
    const gl::GLsizei w = static_cast<gl::GLsizei>(width);
    const gl::GLsizei h = static_cast<gl::GLsizei>(height);
    const gl::GLsizei s = static_cast<gl::GLsizei>(samples);
    gl::gen_renderbuffers(1, &scene_msaa_color_rbo_);
    gl::gen_renderbuffers(1, &scene_msaa_depth_rbo_);
    gl::gen_framebuffers(1, &scene_msaa_fbo_);
    gl::gen_textures(1, &scene_msaa_resolve_tex_);
    gl::gen_framebuffers(1, &scene_msaa_resolve_fbo_);
    if (scene_msaa_color_rbo_ == 0u || scene_msaa_depth_rbo_ == 0u || scene_msaa_fbo_ == 0u ||
        scene_msaa_resolve_tex_ == 0u || scene_msaa_resolve_fbo_ == 0u) {
        destroy_scene_msaa_fbo();
        scene_msaa_fbo_failed_ = true;
        failed_scene_msaa_w_ = width;
        failed_scene_msaa_h_ = height;
        failed_scene_msaa_samples_ = samples;
        return false;
    }
    gl::bind_renderbuffer(gl::kRenderbuffer, scene_msaa_color_rbo_);
    gl::renderbuffer_storage_multisample(gl::kRenderbuffer, s, gl::kRgba8, w, h);
    gl::bind_renderbuffer(gl::kRenderbuffer, scene_msaa_depth_rbo_);
    gl::renderbuffer_storage_multisample(gl::kRenderbuffer, s, gl::kDepthComponent24, w, h);
    gl::bind_renderbuffer(gl::kRenderbuffer, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, scene_msaa_fbo_);
    gl::framebuffer_renderbuffer(gl::kFramebuffer, gl::kColorAttachment0, gl::kRenderbuffer, scene_msaa_color_rbo_);
    gl::framebuffer_renderbuffer(gl::kFramebuffer, gl::kDepthAttachment, gl::kRenderbuffer, scene_msaa_depth_rbo_);
    const gl::GLenum color_buf = gl::kColorAttachment0;
    gl::draw_buffers(1, &color_buf);
    gl::read_buffer(gl::kColorAttachment0);
    const gl::GLenum msaa_status = gl::check_framebuffer_status(gl::kFramebuffer);

    // Matching single-sampled GL_RGBA8 resolve FBO (color-only, no depth RBO): WebGL2 forbids
    // multisample glBlitFramebuffer directly from GL_RGBA8 into an alpha:false (GL_RGB8) FBO 0.
    gl::bind_texture(gl::kTexture2D, scene_msaa_resolve_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8), w, h, 0,
                     gl::kRgba, gl::kUnsignedByte, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, scene_msaa_resolve_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, scene_msaa_resolve_tex_, 0);
    gl::draw_buffers(1, &color_buf);
    gl::read_buffer(gl::kColorAttachment0);
    const gl::GLenum resolve_status = gl::check_framebuffer_status(gl::kFramebuffer);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);

    if (gl::get_error() != gl::kNoError ||
        msaa_status != gl::kFramebufferComplete ||
        resolve_status != gl::kFramebufferComplete) {
        destroy_scene_msaa_fbo();
        scene_msaa_fbo_failed_ = true;
        failed_scene_msaa_w_ = width;
        failed_scene_msaa_h_ = height;
        failed_scene_msaa_samples_ = samples;
        return false;
    }
    scene_msaa_fbo_w_ = width;
    scene_msaa_fbo_h_ = height;
    scene_msaa_fbo_samples_ = samples;
    return true;
}

void Renderer3D::destroy_scene_msaa_fbo() noexcept {
    if (gl::loaded()) {
        if (scene_msaa_fbo_ != 0u) gl::delete_framebuffers(1, &scene_msaa_fbo_);
        if (scene_msaa_color_rbo_ != 0u) gl::delete_renderbuffers(1, &scene_msaa_color_rbo_);
        if (scene_msaa_depth_rbo_ != 0u) gl::delete_renderbuffers(1, &scene_msaa_depth_rbo_);
        if (scene_msaa_resolve_fbo_ != 0u) gl::delete_framebuffers(1, &scene_msaa_resolve_fbo_);
        if (scene_msaa_resolve_tex_ != 0u) gl::delete_textures(1, &scene_msaa_resolve_tex_);
    }
    scene_msaa_fbo_ = scene_msaa_color_rbo_ = scene_msaa_depth_rbo_ = 0u;
    scene_msaa_resolve_fbo_ = scene_msaa_resolve_tex_ = 0u;
    scene_msaa_fbo_w_ = scene_msaa_fbo_h_ = scene_msaa_fbo_samples_ = 0;
    scene_msaa_fbo_failed_ = false;
    failed_scene_msaa_w_ = failed_scene_msaa_h_ = failed_scene_msaa_samples_ = 0;
}

bool Renderer3D::init_shadow_fallback() {
    if (shadow_fallback_tex_ != 0u) return true;
    gl::gen_textures(1, &shadow_fallback_tex_);
    if (shadow_fallback_tex_ == 0u) return false;

    gl::bind_texture(gl::kTexture2D, shadow_fallback_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::GLint>(gl::kCompareRefToTexture));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::GLint>(gl::kLequal));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                     1, 1, 0, gl::kDepthComponent, gl::kUnsignedInt, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::GLuint tmp_fbo = 0u;
    gl::gen_framebuffers(1, &tmp_fbo);
    if (tmp_fbo != 0u) {
        gl::bind_framebuffer(gl::kFramebuffer, tmp_fbo);
        gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_fallback_tex_, 0);
        const gl::GLenum none_buf = gl::kNone;
        gl::draw_buffers(1, &none_buf);
        gl::read_buffer(gl::kNone);
        if (gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete) {
            gl::viewport(0, 0, 1, 1);
            gl::disable(gl::kScissorTest);
            gl::depth_mask(gl::kTrue);
            gl::clear_depth(1.0f);
            gl::clear(gl::kDepthBufferBit);
        }
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        gl::delete_framebuffers(1, &tmp_fbo);
    }
    return true;
}

bool Renderer3D::init_shadow_target(int32_t size, std::string* error_out) {
    destroy_shadow_target();
    const int32_t target_size = std::clamp(size, 256, 4096);
    shadow_target_failed_ = true;
    failed_shadow_size_ = target_size;
    gl::gen_textures(1, &shadow_tex_);
    gl::gen_framebuffers(1, &shadow_fbo_);
    if (shadow_tex_ == 0u || shadow_fbo_ == 0u) {
        if (error_out != nullptr) *error_out = "failed to generate shadow FBO/texture";
        return false;
    }

    gl::bind_texture(gl::kTexture2D, shadow_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::GLint>(gl::kCompareRefToTexture));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::GLint>(gl::kLequal));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                     target_size, target_size, 0,
                     gl::kDepthComponent, gl::kUnsignedInt, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, shadow_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_tex_, 0);
    const gl::GLenum none_buf = gl::kNone;
    gl::draw_buffers(1, &none_buf);
    gl::read_buffer(gl::kNone);
    const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
    if (status == gl::kFramebufferComplete) {
        gl::viewport(0, 0, target_size, target_size);
        gl::disable(gl::kScissorTest);
        gl::depth_mask(gl::kTrue);
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);
    }
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    if (status != gl::kFramebufferComplete) {
        if (error_out != nullptr) *error_out = "shadow FBO incomplete";
        return false;
    }
    shadow_map_size_ = target_size;
    shadow_target_failed_ = false;
    failed_shadow_size_ = 0;
#if !defined(__EMSCRIPTEN__)
    // Static shadow cache (best effort: when it cannot be created the renderer falls back to one combined pass).
    gl::gen_textures(1, &shadow_static_tex_);
    gl::gen_framebuffers(1, &shadow_static_fbo_);
    bool static_ok = shadow_static_tex_ != 0u && shadow_static_fbo_ != 0u;
    if (static_ok) {
        gl::bind_texture(gl::kTexture2D, shadow_static_tex_);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kNearest));
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                         target_size, target_size, 0, gl::kDepthComponent, gl::kUnsignedInt, nullptr);
        gl::bind_texture(gl::kTexture2D, 0u);
        gl::bind_framebuffer(gl::kFramebuffer, shadow_static_fbo_);
        gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_static_tex_, 0);
        gl::draw_buffers(1, &none_buf);
        gl::read_buffer(gl::kNone);
        static_ok = gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete;
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
    }
    if (!static_ok) {
        if (shadow_static_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_static_fbo_);
        if (shadow_static_tex_ != 0u) gl::delete_textures(1, &shadow_static_tex_);
        shadow_static_fbo_ = 0u;
        shadow_static_tex_ = 0u;
    }
    shadow_static_valid_ = false;
#endif
    return true;
}

void Renderer3D::destroy_shadow_target() noexcept {
    if (gl::loaded()) {
        if (shadow_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_fbo_);
        if (shadow_tex_ != 0u) gl::delete_textures(1, &shadow_tex_);
        if (shadow_static_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_static_fbo_);
        if (shadow_static_tex_ != 0u) gl::delete_textures(1, &shadow_static_tex_);
    }
    shadow_fbo_ = 0u;
    shadow_tex_ = 0u;
    shadow_static_fbo_ = 0u;
    shadow_static_tex_ = 0u;
    shadow_static_valid_ = false;
    shadow_valid_ = false;
    last_shadow_cx_ = last_shadow_cz_ = -1e9f;
    last_shadow_half_ = -1.0f;
    last_shadow_match_ms_ = UINT32_MAX;
    last_shadow_time_sec_ = -1e9f;
    last_shadow_fog_ = false;
    last_shadow_hud_team_ = 255u;
    last_shadow_lighting_ = LightingPreset::Day;
    last_shadow_quality_ = kDefaultGraphicsQuality;
    last_shadow_grass_ = false;
    last_shadow_units_ = 0u;
    last_shadow_items_ = 0u;
    last_shadow_pose_hash_ = 0u;
#if defined(__EMSCRIPTEN__)
    destroy_shadow_dyn_target();
#endif
}

#if defined(__EMSCRIPTEN__)
bool Renderer3D::init_shadow_dyn_target() {
    if (shadow_dyn_fbo_ != 0u && shadow_dyn_tex_ != 0u) return true;
    if (shadow_dyn_failed_ || !gl::loaded()) return false;
    destroy_shadow_dyn_target();
    shadow_dyn_failed_ = true;
    gl::gen_textures(1, &shadow_dyn_tex_);
    gl::gen_framebuffers(1, &shadow_dyn_fbo_);
    if (shadow_dyn_tex_ == 0u || shadow_dyn_fbo_ == 0u) {
        destroy_shadow_dyn_target();
        shadow_dyn_failed_ = true;
        return false;
    }
    gl::bind_texture(gl::kTexture2D, shadow_dyn_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::GLint>(gl::kCompareRefToTexture));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareFunc, static_cast<gl::GLint>(gl::kLequal));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kDepthComponent24),
                     kWebDynShadowMapSize, kWebDynShadowMapSize, 0,
                     gl::kDepthComponent, gl::kUnsignedInt, nullptr);
    gl::bind_texture(gl::kTexture2D, 0u);

    gl::bind_framebuffer(gl::kFramebuffer, shadow_dyn_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kDepthAttachment, gl::kTexture2D, shadow_dyn_tex_, 0);
    const gl::GLenum none_buf = gl::kNone;
    gl::draw_buffers(1, &none_buf);
    gl::read_buffer(gl::kNone);
    const gl::GLenum status = gl::check_framebuffer_status(gl::kFramebuffer);
    if (status == gl::kFramebufferComplete) {
        gl::viewport(0, 0, kWebDynShadowMapSize, kWebDynShadowMapSize);
        gl::disable(gl::kScissorTest);
        gl::depth_mask(gl::kTrue);
        gl::clear_depth(1.0f);
        gl::clear(gl::kDepthBufferBit);
    }
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    if (status != gl::kFramebufferComplete) {
        destroy_shadow_dyn_target();
        shadow_dyn_failed_ = true;
        return false;
    }
    shadow_dyn_failed_ = false;
    return true;
}

void Renderer3D::destroy_shadow_dyn_target() noexcept {
    if (gl::loaded()) {
        if (shadow_dyn_fbo_ != 0u) gl::delete_framebuffers(1, &shadow_dyn_fbo_);
        if (shadow_dyn_tex_ != 0u) gl::delete_textures(1, &shadow_dyn_tex_);
    }
    shadow_dyn_fbo_ = 0u;
    shadow_dyn_tex_ = 0u;
    shadow_dyn_valid_ = false;
    shadow_dyn_failed_ = false;
    last_shadow_dyn_time_sec_ = -1e9f;
}

void Renderer3D::draw_shadow_dyn_pass(size_t items_offset,
                                      const float light_view_proj[16],
                                      bool high_detail_units,
                                      int32_t weather_gear) {
    if (shadow_dyn_fbo_ == 0u || shadow_dyn_tex_ == 0u) return;
    gl::bind_framebuffer(gl::kFramebuffer, shadow_dyn_fbo_);
    gl::viewport(0, 0, kWebDynShadowMapSize, kWebDynShadowMapSize);
    gl::disable(gl::kScissorTest);
    gl::disable(gl::kBlend);
    gl::enable(gl::kCullFace);
    gl::cull_face(gl::kBack);
    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::enable(gl::kPolygonOffsetFill);
    gl::polygon_offset(1.25f, 1.8f);
    gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kFalse);
    gl::clear_depth(1.0f);
    gl::clear(gl::kDepthBufferBit);

    shadow_prog_.use();
    shadow_prog_.set_mat4("u_lightViewProj", light_view_proj);
    shadow_prog_.set_int("u_weatherGear", weather_gear);
    shadow_prog_.set_int("u_prepassMode", 0);

    bool cull_on = true;
    auto draw_dyn_asset = [&](const GlModelAsset& shadow_model, uint32_t base_inst, uint32_t count) {
        if (!shadow_model.valid() || count == 0u) return;
        const uint32_t pose_rows = shadow_model.pose_rows();
        shadow_prog_.set_int("u_poseRows", static_cast<int32_t>(pose_rows));
        gl::active_texture(gl::kTexture4);
        gl::bind_texture(gl::kTexture2D,
                         (pose_rows > 0u && shadow_model.pose_tex() != 0u) ? shadow_model.pose_tex() : tex_lib_.fallback_white());
        bind_instance_attribs(shadow_model, base_inst);
        bool any_double = false;
        for (const GlDrawBatch& b : shadow_model.batches()) {
            if (!b.is_blend && b.double_sided) { any_double = true; break; }
        }
        const bool want_cull = !any_double;
        if (want_cull != cull_on) {
            if (want_cull) { gl::enable(gl::kCullFace); gl::cull_face(gl::kBack); }
            else { gl::disable(gl::kCullFace); }
            cull_on = want_cull;
        }
        if (shadow_model.opaque_index_count() > 0u) {
            gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(shadow_model.opaque_index_count()),
                                        gl::kUnsignedInt, nullptr, static_cast<gl::GLsizei>(count));
            ++stats_.shadow_draw_calls;
        } else {
            for (const GlDrawBatch& b : shadow_model.batches()) {
                if (b.is_blend || b.index_count == 0u) continue;
                gl::draw_elements_instanced(
                    gl::kTriangles, static_cast<gl::GLsizei>(b.index_count), gl::kUnsignedInt,
                    reinterpret_cast<const void*>(static_cast<size_t>(b.first_index) * sizeof(uint32_t)),
                    static_cast<gl::GLsizei>(count));
                ++stats_.shadow_draw_calls;
            }
        }
    };
    for (const auto& g : units_.draw_groups()) {
        if (!high_detail_units && g.is_ambient_bug) continue;
        const GlModelAsset* shadow_model =
            (high_detail_units || g.shadow_asset == nullptr) ? g.asset : g.shadow_asset;
        if (shadow_model != nullptr) draw_dyn_asset(*shadow_model, g.base_instance, g.instance_count);
    }
    for (const auto& g : items_.draw_groups()) {
        if (g.asset != nullptr && g.is_dynamic_shadow && !g.skip_shadow) {
            draw_dyn_asset(*g.asset,
                           static_cast<uint32_t>(items_offset) + g.base_instance,
                           g.instance_count);
        }
    }
    gl::disable(gl::kPolygonOffsetFill);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    shadow_dyn_valid_ = true;
}

void Renderer3D::draw_earlyz_prepass(size_t items_offset,
                                     const float view_proj[16],
                                     int32_t weather_gear,
                                     bool fog_enabled,
                                     gl::GLuint fog_tex,
                                     float map_w,
                                     float map_h) {
    if (items_.draw_groups().empty() && units_.draw_groups().empty()) return;
    gl::disable(gl::kBlend);
    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::enable(gl::kPolygonOffsetFill);
    gl::polygon_offset(1.0f, 1.0f);
    gl::color_mask(gl::kFalse, gl::kFalse, gl::kFalse, gl::kFalse);

    shadow_prog_.use();
    shadow_prog_.set_mat4("u_lightViewProj", view_proj);
    shadow_prog_.set_int("u_weatherGear", weather_gear);
    shadow_prog_.set_int("u_prepassMode", 1);
    shadow_prog_.set_int("u_fogEnabled", fog_enabled ? 1 : 0);
    shadow_prog_.set_vec2("u_mapSize", map_w, map_h);
    gl::active_texture(gl::kTexture5);
    gl::bind_texture(gl::kTexture2D, fog_tex);

    auto draw_depth_only = [&](const GlModelAsset& asset, uint32_t base_inst, uint32_t count) {
        if (!asset.valid() || count == 0u) return;
        const uint32_t pose_rows = asset.pose_rows();
        shadow_prog_.set_int("u_poseRows", static_cast<int32_t>(pose_rows));
        gl::active_texture(gl::kTexture4);
        gl::bind_texture(gl::kTexture2D,
                         (pose_rows > 0u && asset.pose_tex() != 0u) ? asset.pose_tex() : tex_lib_.fallback_white());
        bind_instance_attribs(asset, base_inst);
        for (const GlDrawBatch& b : asset.batches()) {
            if (b.is_blend || b.index_count == 0u) continue;
            if (b.double_sided) { gl::disable(gl::kCullFace); }
            else { gl::enable(gl::kCullFace); gl::cull_face(gl::kBack); }
            gl::draw_elements_instanced(
                gl::kTriangles, static_cast<gl::GLsizei>(b.index_count), gl::kUnsignedInt,
                reinterpret_cast<const void*>(static_cast<size_t>(b.first_index) * sizeof(uint32_t)),
                static_cast<gl::GLsizei>(count));
        }
    };

    for (const auto& g : items_.draw_groups()) {
        if (g.asset == nullptr || g.is_powerup || g.is_jello || g.is_canopy || g.is_grass) continue;
        draw_depth_only(*g.asset, static_cast<uint32_t>(items_offset) + g.base_instance, g.instance_count);
    }
    for (const auto& g : units_.draw_groups()) {
        if (g.asset == nullptr) continue;
        draw_depth_only(*g.asset, g.base_instance, g.instance_count);
    }

    shadow_prog_.set_int("u_prepassMode", 0);
    gl::disable(gl::kPolygonOffsetFill);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::bind_vertex_array(0u);
}
#endif
