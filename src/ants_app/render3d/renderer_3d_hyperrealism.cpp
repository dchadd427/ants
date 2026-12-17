#include "ants_app/render3d/renderer_3d.hpp"

#include "ants_app/gl_api.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

namespace ants::app::render3d {

namespace {

constexpr const char* kHyperFullscreenVs = R"GLSL(
out vec2 v_uv;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    v_uv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
)GLSL";

constexpr const char* kHyperBloomFs = R"GLSL(
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_source;
uniform int u_extract;
uniform vec2 u_step;
vec3 tap(float offset) {
    vec3 c = texture(u_source,v_uv+offset*u_step).rgb;
    if (u_extract == 0) return c;
    float y = dot(c,vec3(0.2126,0.7152,0.0722));
    return c*(smoothstep(1.05,1.55,y)*max(y-1.05,0.0)/max(y,0.001));
}
void main() {
    vec3 sum = tap(0.0)*0.227027;
    sum += (tap(-1.0)+tap(1.0))*0.194595;
    sum += (tap(-2.0)+tap(2.0))*0.121622;
    sum += (tap(-3.0)+tap(3.0))*0.054054;
    sum += (tap(-4.0)+tap(4.0))*0.016216;
    fragColor = vec4(sum,1.0);
}
)GLSL";

constexpr const char* kHyperPostFs = R"GLSL(
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_scene;
uniform sampler2D u_depth;
uniform sampler2D u_bloom;
uniform vec3 u_projection; // ortho depth span (zero for perspective), near, far
uniform vec2 u_pixel;
uniform float u_radius;
float distanceAt(vec2 uv) {
    float d = texture(u_depth,uv).r;
    if (u_projection.x > 0.0) return d*u_projection.x;
    return u_projection.y*u_projection.z/mix(u_projection.z,u_projection.y,d);
}
float contactAO() {
    float z = distanceAt(v_uv);
    vec2 slope = vec2(dFdx(z),dFdy(z));
    float angle = 6.2831853*fract(52.982*fract(dot(gl_FragCoord.xy,vec2(0.06711,0.005837))));
    float occlusion = 0.0;
    for (int i=0;i<12;++i) {
        float r = sqrt((float(i)+0.5)/12.0);
        vec2 offset = vec2(cos(angle),sin(angle))*r*u_radius;
        angle += 2.39996323;
        float dz = z-distanceAt(v_uv+offset*u_pixel);
        float rangeCheck = 1.0-smoothstep(0.20,0.66,abs(dz));
        float excess = dz+dot(clamp(slope,vec2(-0.045),vec2(0.045)),offset);
        occlusion += smoothstep(0.018,0.105,excess)*rangeCheck*(1.0-0.42*r);
    }
    return clamp(1.0-occlusion*0.145,0.20,1.0);
}
vec3 film(vec2 uv, float shade) {
    vec3 x = max(texture(u_scene,uv).rgb*shade+texture(u_bloom,uv).rgb*0.24,vec3(0.0));
    x *= vec3(1.025,1.005,0.975);
    vec3 c = clamp((x*(2.51*x+0.03))/(x*(2.43*x+0.59)+0.14),0.0,1.0);
    return c+0.075*c*(1.0-c)*(c-0.5);
}
float luma(vec3 c) { return dot(c,vec3(0.2126,0.7152,0.0722)); }
)GLSL" R"GLSL(
void main() {
    float shade = mix(1.0,contactAO(),0.70);
    vec2 dx = vec2(u_pixel.x,0.0), dy = vec2(0.0,u_pixel.y);
    vec3 c = film(v_uv,shade);
    vec3 w = film(v_uv-dx,shade), e = film(v_uv+dx,shade);
    vec3 n = film(v_uv+dy,shade), s = film(v_uv-dy,shade);
    vec3 lo = min(c,min(min(w,e),min(n,s)));
    vec3 hi = max(c,max(max(w,e),max(n,s)));
    float contrast = luma(hi-lo);
    float edge = smoothstep(0.045,0.18,contrast);
    // Follow the edge tangent. Reject the wider sample pair if it crosses the local luma bounds.
    vec2 dir = vec2(luma(n-s),luma(w-e));
    dir = clamp(dir/(min(abs(dir.x),abs(dir.y))+0.025),-6.0,6.0)*u_pixel;
    vec3 a = 0.5*(film(v_uv-dir/6.0,shade)+film(v_uv+dir/6.0,shade));
    vec3 b = a*0.5+0.25*(film(v_uv-dir*0.5,shade)+film(v_uv+dir*0.5,shade));
    vec3 aa = mix(c,(luma(b)<luma(lo)||luma(b)>luma(hi)) ? a : b,edge*0.84);
    vec3 amp = sqrt(clamp(min(lo,1.0-hi)/max(hi,vec3(0.001)),0.0,1.0));
    vec3 weight = -amp/(8.0-3.0*0.14)*(1.0-edge*0.88);
    vec3 color = clamp((aa+weight*(n+s+w+e))/(1.0+4.0*weight),0.0,1.0);
    // Subtle miniature tilt-shift macro DoF: center combat band stays 100% tack-sharp.
    float zCenter = distanceAt(vec2(0.5,0.5));
    float zHere = distanceAt(v_uv);
    float tiltBand = smoothstep(0.24,0.54,abs(v_uv.y-0.48));
    float depthFactor = smoothstep(0.35,2.40,abs(zHere-zCenter));
    float coc = clamp(tiltBand*(0.68+0.32*depthFactor),0.0,1.0)*2.5;
    if (coc > 0.12) {
        vec3 acc = color;
        float wsum = 1.0;
        float ang = 0.52;
        for (int i = 0; i < 8; ++i) {
            float rad = sqrt((float(i)+0.5)/8.0)*coc;
            vec2 off = vec2(cos(ang),sin(ang))*rad*u_pixel;
            ang += 2.39996323;
            vec2 suv = clamp(v_uv+off,vec2(0.001),vec2(0.999));
            float zs = distanceAt(suv);
            float sw = 1.0 - 0.55*smoothstep(0.18,0.65,zHere-zs);
            acc += film(suv,shade)*sw;
            wsum += sw;
        }
        color = mix(color,acc/wsum,smoothstep(0.12,0.80,coc));
    }
    vec2 vp = v_uv*2.0-1.0;
    color *= clamp(1.0-0.08*dot(vp,vp),0.88,1.0);
    fragColor = vec4(mix(color*12.92,1.055*pow(color,vec3(1.0/2.4))-0.055,
                         step(vec3(0.0031308),color)),1.0);
}
)GLSL";

}  // namespace

void Renderer3D::set_hyperrealism_preview(bool enabled) noexcept {
    hyperrealism_preview_ = enabled;
}

bool Renderer3D::hyperrealism_preview() const noexcept {
    return hyperrealism_preview_;
}

void Renderer3D::bind_hyper_pbr_glows(bool enabled, float time_sec) {
#if !defined(__EMSCRIPTEN__)
    if (!enabled) {
        pbr_prog_.set_int("u_glowCount", 0);
        return;
    }
    float glw_data[32] = {};
    float glw_col[24] = {};
    const int glw_count = static_cast<int>(std::min<size_t>(glows_.size(), 8u));
    for (int i = 0; i < glw_count; ++i) {
        const TerrainGlow& g = glows_[static_cast<size_t>(i)];
        glw_data[i * 4 + 0] = g.x;
        glw_data[i * 4 + 1] = g.z;
        glw_data[i * 4 + 2] = g.radius;
        glw_data[i * 4 + 3] = g.intensity;
        glw_col[i * 3 + 0] = g.r;
        glw_col[i * 3 + 1] = g.g;
        glw_col[i * 3 + 2] = g.b;
    }
    pbr_prog_.set_vec4_array("u_glows[0]", 8, glw_data);
    pbr_prog_.set_vec3_array("u_glowColors[0]", 8, glw_col);
    pbr_prog_.set_int("u_glowCount", glw_count);
    pbr_prog_.set_float("u_time", time_sec);
#else
    (void)enabled;
    (void)time_sec;
#endif
}

bool Renderer3D::ensure_hyper_hdr_fbo(int32_t w, int32_t h) {
    if (hyper_fbo_ && hyper_w_ == w && hyper_h_ == h) return true;
    destroy_hyper_hdr_fbo();
    if (!sky_vao_ || w <= 0 || h <= 0) return false;
    std::string error;
    if ((!hyper_bloom_prog_ && !hyper_bloom_prog_.compile("hyper_bloom", kHyperFullscreenVs, kHyperBloomFs, &error)) ||
        (!hyper_post_prog_ && !hyper_post_prog_.compile("hyper_post", kHyperFullscreenVs, kHyperPostFs, &error))) {
        std::fprintf(stderr, "Hyperrealism preview unavailable: %s\n", error.c_str());
        hyperrealism_preview_ = false;
        return false;
    }

    gl::gen_framebuffers(1, &hyper_fbo_);
    if (!hyper_fbo_) return false;
    gl::gen_framebuffers(2, hyper_bloom_fbo_);
    gl::gen_textures(1, &hyper_color_tex_);
    gl::gen_textures(1, &hyper_depth_tex_);
    gl::gen_textures(2, hyper_bloom_tex_);
    gl::active_texture(gl::kTexture0);
    auto attach = [](gl::GLuint texture, int32_t width, int32_t height, bool depth) {
        gl::bind_texture(gl::kTexture2D, texture);
        const auto filter = static_cast<gl::GLint>(depth ? gl::kNearest : gl::kLinear);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, filter);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, filter);
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
        gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
        if (depth) gl::tex_parameter_i(gl::kTexture2D, gl::kTextureCompareMode, static_cast<gl::GLint>(gl::kNone));
        gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(depth ? gl::kDepthComponent24 : gl::kRgba16f),
                         width, height, 0, depth ? gl::kDepthComponent : gl::kRgba,
                         depth ? gl::kUnsignedInt : gl::kFloat, nullptr);
        gl::framebuffer_texture_2d(gl::kFramebuffer, depth ? gl::kDepthAttachment : gl::kColorAttachment0,
                                   gl::kTexture2D, texture, 0);
    };
    bool ok = hyper_color_tex_ && hyper_depth_tex_;
    if (ok) {
        gl::bind_framebuffer(gl::kFramebuffer, hyper_fbo_);
        attach(hyper_color_tex_, w, h, false);
        attach(hyper_depth_tex_, w, h, true);
        ok = gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete;
    }
    for (int i = 0; i < 2 && ok; ++i) {
        ok = hyper_bloom_fbo_[i] && hyper_bloom_tex_[i];
        if (!ok) break;
        gl::bind_framebuffer(gl::kFramebuffer, hyper_bloom_fbo_[i]);
        attach(hyper_bloom_tex_[i], (w + 1) / 2, (h + 1) / 2, false);
        ok = gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete;
    }
    gl::bind_texture(gl::kTexture2D, 0u);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    if (!ok) {
        destroy_hyper_hdr_fbo();
        return false;
    }
    hyper_w_ = w;
    hyper_h_ = h;
    return true;
}

void Renderer3D::destroy_hyper_hdr_fbo() noexcept {
    if (gl::loaded() && hyper_fbo_ != 0u) {
        gl::delete_framebuffers(1, &hyper_fbo_);
        gl::delete_framebuffers(2, hyper_bloom_fbo_);
        gl::delete_textures(1, &hyper_color_tex_);
        gl::delete_textures(1, &hyper_depth_tex_);
        gl::delete_textures(2, hyper_bloom_tex_);
    }
    hyper_fbo_ = hyper_color_tex_ = hyper_depth_tex_ = 0u;
    hyper_bloom_fbo_[0] = hyper_bloom_fbo_[1] = 0u;
    hyper_bloom_tex_[0] = hyper_bloom_tex_[1] = 0u;
    hyper_w_ = hyper_h_ = 0;
    hyper_active_ = false;
}

void Renderer3D::composite_hyper_hdr(int32_t x, int32_t y, const LayoutRect& clip,
                                     float depth_span, float near_plane, float far_plane, float radius) {
    gl::disable(gl::kBlend);
    gl::disable(gl::kDepthTest);
    gl::disable(gl::kCullFace);
    gl::disable(gl::kScissorTest);
    gl::depth_mask(gl::kFalse);
    gl::color_mask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
    gl::bind_vertex_array(sky_vao_);
    const int32_t bw = (hyper_w_ + 1) / 2;
    const int32_t bh = (hyper_h_ + 1) / 2;
    gl::viewport(0, 0, bw, bh);
    hyper_bloom_prog_.use();
    gl::active_texture(gl::kTexture0);
    for (int i = 0; i < 2; ++i) {
        gl::bind_framebuffer(gl::kFramebuffer, hyper_bloom_fbo_[i]);
        gl::bind_texture(gl::kTexture2D, i == 0 ? hyper_color_tex_ : hyper_bloom_tex_[0]);
        hyper_bloom_prog_.set_int("u_extract", i == 0 ? 1 : 0);
        hyper_bloom_prog_.set_vec2("u_step", i == 0 ? 1.0f / static_cast<float>(bw) : 0.0f,
                                             i == 1 ? 1.0f / static_cast<float>(bh) : 0.0f);
        gl::draw_arrays(gl::kTriangles, 0, 3);
    }
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    gl::viewport(x, y, hyper_w_, hyper_h_);
    gl::enable(gl::kScissorTest);
    gl::scissor(clip.x, clip.y, clip.w, clip.h);
    hyper_post_prog_.use();
    hyper_post_prog_.set_int("u_scene", 0);
    hyper_post_prog_.set_int("u_depth", 1);
    hyper_post_prog_.set_int("u_bloom", 2);
    hyper_post_prog_.set_vec2("u_pixel", 1.0f / static_cast<float>(hyper_w_), 1.0f / static_cast<float>(hyper_h_));
    hyper_post_prog_.set_vec3("u_projection", depth_span, near_plane, far_plane);
    hyper_post_prog_.set_float("u_radius", radius);
    gl::bind_texture(gl::kTexture2D, hyper_color_tex_);
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2D, hyper_depth_tex_);
    gl::active_texture(gl::kTexture2);
    gl::bind_texture(gl::kTexture2D, hyper_bloom_tex_[1]);
    gl::draw_arrays(gl::kTriangles, 0, 3);
    gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, 0u);
    gl::use_program(0u);
}

}  // namespace ants::app::render3d
