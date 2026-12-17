#include "ants_app/render3d/renderer_3d.hpp"

#include "ants_app/gl_api.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_sim/grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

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
float contactAOAt(vec2 uv) {
    float z = distanceAt(uv);
    vec2 slope = vec2(dFdx(z),dFdy(z));
    // Static deterministic 4x4 Bayer phase prevents temporal AO boiling while moving.
    ivec2 px = ivec2(mod(floor(uv / max(u_pixel, vec2(1e-6))), 4.0));
    float bayer = float((px.x + px.y * 4) % 16) / 16.0;
    float angle = 6.2831853 * bayer;
    float occlusion = 0.0;
    for (int i = 0; i < 12; ++i) {
        float r = sqrt((float(i) + 0.5) / 12.0);
        vec2 offset = vec2(cos(angle), sin(angle)) * r * u_radius;
        angle += 2.39996323;
        float dz = z - distanceAt(clamp(uv + offset * u_pixel, vec2(0.001), vec2(0.999)));
        float rangeCheck = 1.0 - smoothstep(0.20, 0.66, abs(dz));
        float excess = dz + dot(clamp(slope, vec2(-0.045), vec2(0.045)), offset);
        occlusion += smoothstep(0.018, 0.105, excess) * rangeCheck * (1.0 - 0.42 * r);
    }
    return clamp(1.0 - occlusion * 0.145, 0.22, 1.0);
}
float smoothedAO() {
    float z0 = distanceAt(v_uv);
    float ao0 = contactAOAt(v_uv);
    vec2 ox = vec2(u_pixel.x * 1.5, 0.0), oy = vec2(0.0, u_pixel.y * 1.5);
    float sum = ao0 * 2.0;
    float wsum = 2.0;
    vec2 offs[4] = vec2[4](ox, -ox, oy, -oy);
    for (int i = 0; i < 4; ++i) {
        vec2 suv = clamp(v_uv + offs[i], vec2(0.001), vec2(0.999));
        float w = 1.0 - smoothstep(0.03, 0.14, abs(distanceAt(suv) - z0));
        sum += contactAOAt(suv) * w;
        wsum += w;
    }
    return sum / wsum;
}
vec3 film(vec2 uv, float shade) {
    vec3 x = max(texture(u_scene, uv).rgb * shade + texture(u_bloom, uv).rgb * 0.24, vec3(0.0));
    x *= vec3(1.022, 1.004, 0.978);
    vec3 c = clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
    return c + 0.068 * c * (1.0 - c) * (c - 0.5);
}
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
)GLSL" R"GLSL(
void main() {
    float shade = mix(1.0, smoothedAO(), 0.72);
    vec2 dx = vec2(u_pixel.x, 0.0), dy = vec2(0.0, u_pixel.y);
    // FXAA 3.11 quality edge & subpixel anti-aliasing (eliminates moving edge/grass shimmer).
    vec3 c  = film(v_uv, shade);
    vec3 n  = film(v_uv + dy, shade);
    vec3 s  = film(v_uv - dy, shade);
    vec3 e  = film(v_uv + dx, shade);
    vec3 w  = film(v_uv - dx, shade);
    vec3 nw = film(v_uv - dx + dy, shade);
    vec3 ne = film(v_uv + dx + dy, shade);
    vec3 sw = film(v_uv - dx - dy, shade);
    vec3 se = film(v_uv + dx - dy, shade);

    float lC = luma(c), lN = luma(n), lS = luma(s), lE = luma(e), lW = luma(w);
    float lNW = luma(nw), lNE = luma(ne), lSW = luma(sw), lSE = luma(se);
    float lMin = min(lC, min(min(lN, lS), min(lE, lW)));
    float lMax = max(lC, max(max(lN, lS), max(lE, lW)));
    float lRange = lMax - lMin;

    vec3 aa = c;
    float edgeMask = 0.0;
    if (lRange >= max(0.0312, lMax * 0.10)) {
        edgeMask = smoothstep(0.035, 0.14, lRange);
        float edgeH = abs(lNW + lNE - 2.0 * lN) + 2.0 * abs(lW + lE - 2.0 * lC) + abs(lSW + lSE - 2.0 * lS);
        float edgeV = abs(lNW + lSW - 2.0 * lW) + 2.0 * abs(lN + lS - 2.0 * lC) + abs(lNE + lSE - 2.0 * lE);
        bool isHoriz = (edgeH >= edgeV);
        float stepLen = isHoriz ? u_pixel.y : u_pixel.x;
        float lPos = isHoriz ? lN : lE;
        float lNeg = isHoriz ? lS : lW;
        float gPos = abs(lPos - lC);
        float gNeg = abs(lNeg - lC);
        if (gNeg > gPos) stepLen = -stepLen;
        float lLocalAvg = 0.5 * ((gNeg > gPos ? lNeg : lPos) + lC);
        float gScaled = 0.25 * max(gPos, gNeg);

        vec2 curUv = v_uv;
        if (isHoriz) curUv.y += stepLen * 0.5;
        else curUv.x += stepLen * 0.5;
        vec2 stepDir = isHoriz ? vec2(u_pixel.x, 0.0) : vec2(0.0, u_pixel.y);
        vec2 uv1 = curUv - stepDir;
        vec2 uv2 = curUv + stepDir;
        float end1 = luma(film(uv1, shade)) - lLocalAvg;
        float end2 = luma(film(uv2, shade)) - lLocalAvg;
        bool reached1 = abs(end1) >= gScaled;
        bool reached2 = abs(end2) >= gScaled;
        for (int k = 0; k < 5; ++k) {
            if (reached1 && reached2) break;
            if (!reached1) { uv1 -= stepDir * 1.5; end1 = luma(film(uv1, shade)) - lLocalAvg; reached1 = abs(end1) >= gScaled; }
            if (!reached2) { uv2 += stepDir * 1.5; end2 = luma(film(uv2, shade)) - lLocalAvg; reached2 = abs(end2) >= gScaled; }
        }
        float d1 = isHoriz ? (v_uv.x - uv1.x) : (v_uv.y - uv1.y);
        float d2 = isHoriz ? (uv2.x - v_uv.x) : (uv2.y - v_uv.y);
        float distMin = min(d1, d2);
        float pixelOffset = -distMin / max(d1 + d2, 1e-5) + 0.5;
        bool goodSpan = ((d1 < d2) ? (end1 < 0.0) : (end2 < 0.0)) != (lC < lLocalAvg);
        float finalOff = goodSpan ? pixelOffset : 0.0;
        float subL = (2.0 * (lN + lS + lE + lW) + lNW + lNE + lSW + lSE) / 12.0;
        float subOff = clamp(abs(subL - lC) / max(lRange, 1e-4), 0.0, 1.0);
        subOff = smoothstep(0.0, 1.0, subOff);
        finalOff = max(finalOff, subOff * subOff * 0.78);
        vec2 finalUv = v_uv;
        if (isHoriz) finalUv.y += finalOff * stepLen;
        else finalUv.x += finalOff * stepLen;
        aa = film(finalUv, shade);
    }
    // Ultra-gentle non-edge micro-contrast (0.06) to preserve 2K photogrammetry grain without shimmering edges.
    vec3 lo = min(c, min(min(w, e), min(n, s)));
    vec3 hi = max(c, max(max(w, e), max(n, s)));
    vec3 amp = sqrt(clamp(min(lo, 1.0 - hi) / max(hi, vec3(0.001)), 0.0, 1.0));
    vec3 weight = -amp / (8.0 - 3.0 * 0.06) * (1.0 - edgeMask * 0.95);
    vec3 color = clamp((aa + weight * (n + s + w + e)) / (1.0 + 4.0 * weight), 0.0, 1.0);
)GLSL" R"GLSL(
    // Subtle miniature tilt-shift macro DoF: central combat band stays 100% tack-sharp.
    float zCenter = distanceAt(vec2(0.5, 0.5));
    float zHere = distanceAt(v_uv);
    float tiltBand = smoothstep(0.25, 0.55, abs(v_uv.y - 0.48));
    float depthFactor = smoothstep(0.40, 2.50, abs(zHere - zCenter));
    float coc = clamp(tiltBand * (0.68 + 0.32 * depthFactor), 0.0, 1.0) * 2.3;
    if (coc > 0.14) {
        vec3 acc = color;
        float wsum = 1.0;
        float ang = 0.52;
        for (int i = 0; i < 8; ++i) {
            float rad = sqrt((float(i) + 0.5) / 8.0) * coc;
            vec2 off = vec2(cos(ang), sin(ang)) * rad * u_pixel;
            ang += 2.39996323;
            vec2 suv = clamp(v_uv + off, vec2(0.001), vec2(0.999));
            float zs = distanceAt(suv);
            float sw = 1.0 - 0.55 * smoothstep(0.18, 0.65, zHere - zs);
            acc += film(suv, shade) * sw;
            wsum += sw;
        }
        color = mix(color, acc / wsum, smoothstep(0.14, 0.85, coc));
    }
    vec2 vp = v_uv * 2.0 - 1.0;
    color *= clamp(1.0 - 0.075 * dot(vp, vp), 0.89, 1.0);
    fragColor = vec4(mix(color * 12.92, 1.055 * pow(color, vec3(1.0 / 2.4)) - 0.055,
                         step(vec3(0.0031308), color)), 1.0);
}
)GLSL";

// GPU-Instanced 3D Micro-Debris Scatter shaders (organic pebbles, fallen twigs, micro grass sprouts).
constexpr const char* kHyperDebrisVs = R"GLSL(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec4 i_posScale;  // xyz=world pos, w=uniform scale
layout(location = 3) in vec4 i_rotRough;  // x=yaw, y=tilt, z=squashY, w=roughness
layout(location = 4) in vec4 i_colorKind; // rgb=linear albedo, w=kind (0=pebble,1=twig,2=grass)

uniform mat4 u_viewProj;
uniform float u_time;

out vec3 v_worldPos;
out vec3 v_normal;
out vec3 v_albedo;
out float v_rough;
out float v_kind;

void main() {
    float cy = cos(i_rotRough.x), sy = sin(i_rotRough.x);
    float ct = cos(i_rotRough.y), st = sin(i_rotRough.y);
    vec3 p = a_pos;
    p.y *= i_rotRough.z;
    // Gentle breeze sway on micro grass shoots.
    if (i_colorKind.w > 1.5) {
        float sway = sin(u_time * 2.1 + i_posScale.x * 1.9 + i_posScale.z * 1.3) * 0.14 * max(a_pos.y, 0.0);
        p.x += sway;
    }
    // Tilt around X then rotate around Y.
    vec3 pt = vec3(p.x, p.y * ct - p.z * st, p.y * st + p.z * ct);
    vec3 pr = vec3(pt.x * cy + pt.z * sy, pt.y, -pt.x * sy + pt.z * cy);
    vec3 nt = vec3(a_normal.x, a_normal.y * ct - a_normal.z * st, a_normal.y * st + a_normal.z * ct);
    vec3 nr = normalize(vec3(nt.x * cy + nt.z * sy, nt.y, -nt.x * sy + nt.z * cy));
    vec3 wp = i_posScale.xyz + pr * i_posScale.w;
    v_worldPos = wp;
    v_normal = nr;
    v_albedo = i_colorKind.rgb;
    v_rough = i_rotRough.w;
    v_kind = i_colorKind.w;
    gl_Position = u_viewProj * vec4(wp, 1.0);
}
)GLSL";

constexpr const char* kHyperDebrisFs = R"GLSL(
in vec3 v_worldPos;
in vec3 v_normal;
in vec3 v_albedo;
in float v_rough;
in float v_kind;

uniform mat4 u_lightViewProj;
uniform sampler2DShadow u_shadowMap;
uniform sampler2D u_hdriTex;
uniform int u_hasHdri;
uniform int u_useShadowMap;
uniform float u_shadowTexel;
uniform float u_shadowStrength;
uniform vec3 u_cameraPos;
uniform vec3 u_keyDir;
uniform vec3 u_keyColor;
uniform vec3 u_fillDir;
uniform vec3 u_fillColor;
uniform vec3 u_skyColor;
uniform vec3 u_groundColor;
uniform vec4 u_glows[8];
uniform vec3 u_glowColors[8];
uniform int u_glowCount;
uniform float u_time;

out vec4 fragColor;

float sampleDebrisShadow(vec3 wp, vec3 N) {
    vec4 ls = u_lightViewProj * vec4(wp + N * 0.012, 1.0);
    vec3 proj = ls.xyz / max(ls.w, 1e-5) * 0.5 + 0.5;
    if (proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0 || proj.z > 1.0) return 1.0;
    float s = u_shadowTexel * 1.4;
    float z = proj.z - 0.0005;
    float vis = 0.0;
    vis += texture(u_shadowMap, vec3(proj.xy + vec2(-s, -s), z));
    vis += texture(u_shadowMap, vec3(proj.xy + vec2( s, -s), z));
    vis += texture(u_shadowMap, vec3(proj.xy + vec2(-s,  s), z));
    vis += texture(u_shadowMap, vec3(proj.xy + vec2( s,  s), z));
    return vis * 0.25;
}

void main() {
    vec3 N = normalize(v_normal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(u_cameraPos - v_worldPos);
    // Specular AA so tiny 3D pebbles & grass shoots never shimmer in motion.
    vec3 dNx = dFdx(N), dNy = dFdy(N);
    float rough = sqrt(clamp(v_rough * v_rough + (dot(dNx, dNx) + dot(dNy, dNy)) * 0.55, 0.14, 0.98));

    float sh = (u_useShadowMap != 0) ? sampleDebrisShadow(v_worldPos, N) : 1.0;
    float shMul = mix(1.0 - clamp(u_shadowStrength, 0.0, 0.88), 1.0, sh);
    float NoL = max(dot(N, u_keyDir), 0.0);
    float NoF = max(dot(N, u_fillDir), 0.0);
    vec3 H = normalize(u_keyDir + V);
    float NoH = max(dot(N, H), 0.0);
    float a2 = rough * rough * rough * rough;
    float d = NoH * NoH * (a2 - 1.0) + 1.0;
    float spec = (a2 / max(3.14159265 * d * d, 1e-5)) * 0.04 * NoL * shMul;

    vec3 envDiff = mix(u_groundColor * 0.85, u_skyColor * 1.05, N.y * 0.5 + 0.5) * 0.26;
    vec3 envSpec = vec3(0.0);
    if (u_hasHdri != 0) {
        vec3 R = reflect(-V, N);
        float hu = atan(R.z, R.x) * 0.15915494 + 0.5;
        float hv = acos(clamp(R.y, -1.0, 1.0)) * 0.31830989;
        vec3 hdri = textureLod(u_hdriTex, vec2(hu, hv), clamp(rough * 6.0, 1.0, 6.0)).rgb;
        hdri = hdri / (vec3(1.0) + hdri * 0.18);
        float fres = 0.04 + 0.96 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
        envSpec = hdri * fres * (1.0 - rough) * 0.45;
    }

    float baseAo = mix(0.62, 1.0, smoothstep(-0.005, 0.045, v_worldPos.y));
    vec3 lit = v_albedo * (u_keyColor * (NoL * shMul * 0.34) + u_fillColor * (NoF * 0.14) + envDiff) * baseAo
             + u_keyColor * spec + envSpec * baseAo;

    if (u_glowCount > 0) {
        for (int gi = 0; gi < 8; ++gi) {
            if (gi >= u_glowCount) break;
            vec4 glw = u_glows[gi];
            vec3 toL = vec3(glw.x, 0.38, glw.y) - v_worldPos;
            float dist = length(toL);
            vec3 L = toL / max(dist, 0.001);
            float flick = 0.80 + 0.14 * sin(u_time * 13.7 + float(gi) * 2.3) + 0.08 * sin(u_time * 27.3 + float(gi) * 5.1);
            float rad = max(glw.z * 1.50, 0.65);
            float att = exp(-(dist * dist) / (rad * rad * 0.50)) * glw.w * flick;
            float wrap = clamp((dot(N, L) + 0.40) / 1.40, 0.0, 1.0);
            lit += v_albedo * u_glowColors[gi] * vec3(1.45, 0.78, 0.30) * (att * wrap * 1.8);
        }
    }
    fragColor = vec4(lit, 1.0);
}
)GLSL";

struct DebrisVertex {
    float px, py, pz;
    float nx, ny, nz;
};

struct DebrisInstance {
    float x, y, z, scale;
    float yaw, tilt, squash_y, rough;
    float r, g, b, kind;
};

uint32_t hash_u32(uint32_t x) noexcept {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

float rand01(uint32_t& state) noexcept {
    state = hash_u32(state + 0x9e3779b9u);
    return static_cast<float>(state & 0x00ffffffu) / static_cast<float>(0x01000000u);
}

void build_pebble_mesh(std::vector<DebrisVertex>& verts, std::vector<uint32_t>& idx) {
    // Organic river-worn 3D pebble (subdivided octahedron with deterministic asymmetric flattening).
    const int stacks = 5;
    const int slices = 8;
    verts.clear();
    idx.clear();
    constexpr float kPi = 3.14159265f;
    for (int i = 0; i <= stacks; ++i) {
        const float v = static_cast<float>(i) / static_cast<float>(stacks);
        const float phi = v * kPi;
        const float sp = std::sin(phi);
        const float cp = std::cos(phi);
        for (int j = 0; j <= slices; ++j) {
            const float u = static_cast<float>(j) / static_cast<float>(slices);
            const float theta = u * 2.0f * kPi;
            const float nx = sp * std::cos(theta);
            const float ny = cp;
            const float nz = sp * std::sin(theta);
            const float lump = 1.0f + 0.16f * std::sin(theta * 2.0f + 0.4f) * sp + 0.10f * std::cos(theta * 3.0f - phi);
            const float px = nx * lump * 1.18f;
            const float py = (ny * 0.58f + 0.42f) * lump;  // bottom sits near y=0
            const float pz = nz * lump * 0.92f;
            verts.push_back({px, py, pz, nx, ny, nz});
        }
    }
    const uint32_t stride = static_cast<uint32_t>(slices + 1);
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            const uint32_t a = static_cast<uint32_t>(i) * stride + static_cast<uint32_t>(j);
            const uint32_t b = a + stride;
            idx.push_back(a); idx.push_back(b); idx.push_back(a + 1u);
            idx.push_back(a + 1u); idx.push_back(b); idx.push_back(b + 1u);
        }
    }
}

void build_twig_mesh(std::vector<DebrisVertex>& verts, std::vector<uint32_t>& idx) {
    // Slightly curved tapered fallen backyard bark twig lying flat on the soil.
    verts.clear();
    idx.clear();
    constexpr float kPi = 3.14159265f;
    const int segs = 4;
    const int ring = 6;
    for (int i = 0; i <= segs; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(segs);
        const float z = (t - 0.5f) * 3.6f;
        const float bend_x = std::sin(t * kPi) * 0.24f;
        const float rad = (0.20f - 0.08f * t);
        for (int j = 0; j <= ring; ++j) {
            const float a = static_cast<float>(j) / static_cast<float>(ring) * 2.0f * kPi;
            const float ca = std::cos(a), sa = std::sin(a);
            const float px = bend_x + ca * rad;
            const float py = std::max(0.0f, rad * 0.65f + sa * rad);
            const float pz = z;
            verts.push_back({px, py, pz, ca, sa, 0.0f});
        }
    }
    const uint32_t stride = static_cast<uint32_t>(ring + 1);
    for (int i = 0; i < segs; ++i) {
        for (int j = 0; j < ring; ++j) {
            const uint32_t a = static_cast<uint32_t>(i) * stride + static_cast<uint32_t>(j);
            const uint32_t b = a + stride;
            idx.push_back(a); idx.push_back(b); idx.push_back(a + 1u);
            idx.push_back(a + 1u); idx.push_back(b); idx.push_back(b + 1u);
        }
    }
}

void build_grass_tuft_mesh(std::vector<DebrisVertex>& verts, std::vector<uint32_t>& idx) {
    // 3 arched natural micro grass blades radiating from one grounded root.
    verts.clear();
    idx.clear();
    constexpr float kPi = 3.14159265f;
    for (int b = 0; b < 3; ++b) {
        const float ang = static_cast<float>(b) * (2.0f * kPi / 3.0f) + 0.35f;
        const float ca = std::cos(ang), sa = std::sin(ang);
        const float tx = -sa, tz = ca;
        const float h_mul = 0.85f + 0.28f * static_cast<float>(b % 2);
        const uint32_t base = static_cast<uint32_t>(verts.size());
        const float hs[4] = {0.0f, 0.45f, 0.95f, 1.45f};
        const float ws[4] = {0.16f, 0.13f, 0.08f, 0.0f};
        const float leans[4] = {0.0f, 0.14f, 0.44f, 0.88f};
        for (int s = 0; s < 3; ++s) {
            const float y = hs[s] * h_mul;
            const float l = leans[s] * h_mul;
            const float w = ws[s];
            const float nx = -ca * 0.45f, ny = 0.89f, nz = -sa * 0.45f;
            verts.push_back({ca * l - tx * w, y, sa * l - tz * w, nx, ny, nz});
            verts.push_back({ca * l + tx * w, y, sa * l + tz * w, nx, ny, nz});
        }
        verts.push_back({ca * leans[3] * h_mul, hs[3] * h_mul, sa * leans[3] * h_mul, -ca * 0.5f, 0.86f, -sa * 0.5f});
        idx.push_back(base + 0u); idx.push_back(base + 1u); idx.push_back(base + 2u);
        idx.push_back(base + 1u); idx.push_back(base + 3u); idx.push_back(base + 2u);
        idx.push_back(base + 2u); idx.push_back(base + 3u); idx.push_back(base + 4u);
        idx.push_back(base + 3u); idx.push_back(base + 5u); idx.push_back(base + 4u);
        idx.push_back(base + 4u); idx.push_back(base + 5u); idx.push_back(base + 6u);
    }
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const auto sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

gl::GLuint upload_photo_array_3(const std::array<std::string, 3>& paths, bool srgb) {
    DecodedImage imgs[3]{};
    int w = 0, h = 0;
    for (size_t i = 0; i < 3; ++i) {
        std::vector<uint8_t> bytes;
        if (!read_file_bytes(paths[i], bytes)) return 0u;
        if (!decode_png_rgba(bytes.data(), bytes.size(), imgs[i])) return 0u;
        if (i == 0u) {
            w = imgs[i].width;
            h = imgs[i].height;
        } else if (imgs[i].width != w || imgs[i].height != h) {
            return 0u;
        }
    }
    if (w <= 0 || h <= 0) return 0u;
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2DArray, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    const gl::GLint internal_fmt = static_cast<gl::GLint>(srgb ? gl::kSrgb8Alpha8 : gl::kRgba8);
    gl::tex_image_3d(gl::kTexture2DArray, 0, internal_fmt, w, h, 3, 0, gl::kRgba, gl::kUnsignedByte, nullptr);
    for (int layer = 0; layer < 3; ++layer) {
        gl::tex_sub_image_3d(gl::kTexture2DArray, 0, 0, 0, layer, w, h, 1, gl::kRgba, gl::kUnsignedByte,
                             imgs[layer].rgba.data());
    }
    gl::generate_mipmap(gl::kTexture2DArray);
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinearMipmapLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_f(gl::kTexture2DArray, gl::kTextureMaxAnisotropy, 16.0f);
    gl::bind_texture(gl::kTexture2DArray, 0u);
    return tex;
}

gl::GLuint upload_hdri_rgbf(const std::string& path) {
    std::vector<uint8_t> bytes;
    if (!read_file_bytes(path, bytes) || bytes.size() < 8u) return 0u;
    uint32_t w = 0u, h = 0u;
    std::memcpy(&w, bytes.data(), 4u);
    std::memcpy(&h, bytes.data() + 4u, 4u);
    const size_t pixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (w == 0u || h == 0u || bytes.size() < 8u + pixels * 12u) return 0u;
    std::vector<float> rgba(pixels * 4u, 1.0f);
    const float* src = reinterpret_cast<const float*>(bytes.data() + 8u);
    for (size_t i = 0; i < pixels; ++i) {
        rgba[i * 4u + 0u] = src[i * 3u + 0u];
        rgba[i * 4u + 1u] = src[i * 3u + 1u];
        rgba[i * 4u + 2u] = src[i * 3u + 2u];
        rgba[i * 4u + 3u] = 1.0f;
    }
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2D, tex);
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba16f),
                     static_cast<gl::GLsizei>(w), static_cast<gl::GLsizei>(h), 0,
                     gl::kRgba, gl::kFloat, rgba.data());
    gl::generate_mipmap(gl::kTexture2D);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinearMipmapLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::bind_texture(gl::kTexture2D, 0u);
    return tex;
}

}  // namespace

void Renderer3D::set_hyperrealism_preview(bool enabled) noexcept {
    hyperrealism_preview_ = enabled;
}

bool Renderer3D::hyperrealism_preview() const noexcept {
    return hyperrealism_preview_;
}

bool Renderer3D::load_hyper_photo_assets(const std::string& dir) {
#if defined(__EMSCRIPTEN__)
    (void)dir;
    return false;
#else
    if (!gl::loaded() || dir.empty()) return false;
    destroy_hyper_photo_and_debris();
    const std::string sep = (dir.back() == '/' || dir.back() == '\\') ? "" : "/";
    const std::array<std::string, 3> albs = {dir + sep + "sand_albedo.png", dir + sep + "mud_albedo.png", dir + sep + "grass_albedo.png"};
    const std::array<std::string, 3> nrms = {dir + sep + "sand_normal.png", dir + sep + "mud_normal.png", dir + sep + "grass_normal.png"};
    const std::array<std::string, 3> rhs  = {dir + sep + "sand_rh.png",     dir + sep + "mud_rh.png",     dir + sep + "grass_rh.png"};
    hyper_photo_albedo_ = upload_photo_array_3(albs, true);
    hyper_photo_normal_ = upload_photo_array_3(nrms, false);
    hyper_photo_rh_     = upload_photo_array_3(rhs, false);
    hyper_hdri_tex_     = upload_hdri_rgbf(dir + sep + "garden_hdri_512x256.rgbf");
    return hyper_photo_albedo_ != 0u && hyper_photo_normal_ != 0u && hyper_photo_rh_ != 0u && hyper_hdri_tex_ != 0u;
#endif
}

void Renderer3D::destroy_hyper_photo_and_debris() noexcept {
    if (gl::loaded()) {
        if (hyper_hdri_tex_ != 0u) gl::delete_textures(1, &hyper_hdri_tex_);
        if (hyper_photo_albedo_ != 0u) gl::delete_textures(1, &hyper_photo_albedo_);
        if (hyper_photo_normal_ != 0u) gl::delete_textures(1, &hyper_photo_normal_);
        if (hyper_photo_rh_ != 0u) gl::delete_textures(1, &hyper_photo_rh_);
        for (int i = 0; i < 3; ++i) {
            if (hyper_debris_vao_[i] != 0u) gl::delete_vertex_arrays(1, &hyper_debris_vao_[i]);
            if (hyper_debris_vbo_[i] != 0u) gl::delete_buffers(1, &hyper_debris_vbo_[i]);
            if (hyper_debris_ibo_[i] != 0u) gl::delete_buffers(1, &hyper_debris_ibo_[i]);
            if (hyper_debris_inst_vbo_[i] != 0u) gl::delete_buffers(1, &hyper_debris_inst_vbo_[i]);
        }
    }
    hyper_hdri_tex_ = hyper_photo_albedo_ = hyper_photo_normal_ = hyper_photo_rh_ = 0u;
    for (int i = 0; i < 3; ++i) {
        hyper_debris_vao_[i] = hyper_debris_vbo_[i] = hyper_debris_ibo_[i] = hyper_debris_inst_vbo_[i] = 0u;
        hyper_debris_index_count_[i] = hyper_debris_inst_count_[i] = 0u;
    }
    hyper_debris_grid_w_ = hyper_debris_grid_h_ = 0;
    hyper_debris_grid_hash_ = 0u;
}

void Renderer3D::bind_hyper_terrain_textures(bool enabled) const noexcept {
#if !defined(__EMSCRIPTEN__)
    if (!enabled || !gl::loaded()) return;
    if (hyper_hdri_tex_ != 0u) {
        gl::active_texture(gl::kTexture7);
        gl::bind_texture(gl::kTexture2D, hyper_hdri_tex_);
    }
    if (hyper_photo_albedo_ != 0u && hyper_photo_normal_ != 0u && hyper_photo_rh_ != 0u) {
        gl::active_texture(gl::kTexture8);
        gl::bind_texture(gl::kTexture2DArray, hyper_photo_albedo_);
        gl::active_texture(gl::kTexture0 + 9u);
        gl::bind_texture(gl::kTexture2DArray, hyper_photo_normal_);
        gl::active_texture(gl::kTexture0 + 10u);
        gl::bind_texture(gl::kTexture2DArray, hyper_photo_rh_);
    }
    gl::active_texture(gl::kTexture0);
#else
    (void)enabled;
#endif
}

void Renderer3D::bind_hyper_pbr_extras(bool enabled, float time_sec) {
#if !defined(__EMSCRIPTEN__)
    // Always pin distinct texture units so sampler2D (u_hdriTex) never collides with sampler2DArray on unit 0.
    pbr_prog_.set_int("u_hdriTex", 7);
    pbr_prog_.set_int("u_photoAlbedoArr", 8);
    pbr_prog_.set_int("u_photoNormalArr", 9);
    pbr_prog_.set_int("u_photoRhArr", 10);
    if (!enabled) {
        pbr_prog_.set_int("u_glowCount", 0);
        pbr_prog_.set_int("u_hasHdri", 0);
        pbr_prog_.set_int("u_hasPhotoTex", 0);
        return;
    }
    pbr_prog_.set_int("u_hasHdri", hyper_hdri_tex_ != 0u ? 1 : 0);
    const bool has_photo = hyper_photo_albedo_ != 0u && hyper_photo_normal_ != 0u && hyper_photo_rh_ != 0u;
    pbr_prog_.set_int("u_hasPhotoTex", has_photo ? 1 : 0);
    if (hyper_hdri_tex_ != 0u) {
        gl::active_texture(gl::kTexture7);
        gl::bind_texture(gl::kTexture2D, hyper_hdri_tex_);
    }
    if (has_photo) {
        gl::active_texture(gl::kTexture8);
        gl::bind_texture(gl::kTexture2DArray, hyper_photo_albedo_);
        gl::active_texture(gl::kTexture0 + 9u);
        gl::bind_texture(gl::kTexture2DArray, hyper_photo_normal_);
        gl::active_texture(gl::kTexture0 + 10u);
        gl::bind_texture(gl::kTexture2DArray, hyper_photo_rh_);
    }
    gl::active_texture(gl::kTexture0);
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

void Renderer3D::ensure_hyper_debris_for_level(const ants::sim::Grid& grid) {
#if defined(__EMSCRIPTEN__)
    (void)grid;
#else
    const int32_t gw = static_cast<int32_t>(grid.width());
    const int32_t gh = static_cast<int32_t>(grid.height());
    if (gw <= 0 || gh <= 0 || !gl::loaded()) return;
    uint64_t h = UINT64_C(14695981039346656037);
    for (int32_t y = 0; y < gh; ++y) {
        for (int32_t x = 0; x < gw; ++x) {
            const auto& cell = grid.get_cell({x, y});
            h ^= static_cast<uint64_t>(cell.terrain_type) | (static_cast<uint64_t>(cell.static_solid ? 1u : 0u) << 8u);
            h *= UINT64_C(1099511628211);
        }
    }
    if (hyper_debris_vao_[0] != 0u && hyper_debris_grid_w_ == gw && hyper_debris_grid_h_ == gh && hyper_debris_grid_hash_ == h) {
        return;
    }
    std::string err;
    if (!hyper_debris_prog_ && !hyper_debris_prog_.compile("hyper_debris", kHyperDebrisVs, kHyperDebrisFs, &err)) {
        std::fprintf(stderr, "Hyperrealism debris shader unavailable: %s\n", err.c_str());
        return;
    }

    std::vector<DebrisInstance> insts[3];
    insts[0].reserve(2600u);
    insts[1].reserve(700u);
    insts[2].reserve(900u);

    auto is_mud = [&](int32_t x, int32_t y) -> bool {
        if (!grid.in_bounds(x, y)) return false;
        const auto& c = grid.get_cell({x, y});
        return c.is_mud || c.surface_type == ants::sim::SurfaceType::Mud;
    };
    auto is_water = [&](int32_t x, int32_t y) -> bool {
        if (!grid.in_bounds(x, y)) return false;
        return grid.get_cell({x, y}).terrain_type == ants::sim::TERRAIN_WATER;
    };

    for (int32_t y = 1; y < gh - 1; ++y) {
        for (int32_t x = 1; x < gw - 1; ++x) {
            const auto& cell = grid.get_cell({x, y});
            if (cell.base_owner_team != 255u || cell.static_solid) continue;
            if (cell.terrain_type != ants::sim::TERRAIN_WALKABLE) continue;
            // Keep immediate shoreline clear of floating pebbles over recessed water.
            if (is_water(x - 1, y) || is_water(x + 1, y) || is_water(x, y - 1) || is_water(x, y + 1)) continue;

            uint32_t rng = hash_u32(static_cast<uint32_t>(x * 73856093) ^ static_cast<uint32_t>(y * 19349663) ^ 0x51a7c3u);
            const bool mud_here = (cell.is_mud || cell.surface_type == ants::sim::SurfaceType::Mud);
            const bool mud_edge = !mud_here && (is_mud(x - 1, y) || is_mud(x + 1, y) || is_mud(x, y - 1) || is_mud(x, y + 1));

            // 1. Organic 3D river pebbles & dirt clods (2-3 per sand tile, 1-2 per mud tile).
            const int peb_n = mud_edge ? 3 : (mud_here ? 1 : 2);
            for (int k = 0; k < peb_n; ++k) {
                if (insts[0].size() >= 2600u) break;
                if (rand01(rng) > (mud_edge ? 0.82f : 0.42f)) continue;
                const float wx = static_cast<float>(x) + 0.12f + rand01(rng) * 0.76f;
                const float wz = static_cast<float>(y) + 0.12f + rand01(rng) * 0.76f;
                const float sc = 0.030f + rand01(rng) * 0.048f;
                const float yaw = rand01(rng) * 6.2831853f;
                const float tilt = (rand01(rng) - 0.5f) * 0.28f;
                const float sq = 0.50f + rand01(rng) * 0.42f;
                const float rough = mud_here ? (0.26f + rand01(rng) * 0.24f) : (0.56f + rand01(rng) * 0.30f);
                const float tone = rand01(rng);
                float r = 0.44f, g = 0.38f, b = 0.30f;
                if (tone < 0.33f) { r = 0.26f; g = 0.25f; b = 0.27f; }       // dark river slate
                else if (tone < 0.68f) { r = 0.54f; g = 0.44f; b = 0.33f; }  // warm sandstone
                else { r = 0.68f; g = 0.62f; b = 0.52f; }                    // pale quartz grit
                if (mud_here) { r *= 0.62f; g *= 0.58f; b *= 0.54f; }
                insts[0].push_back({wx, -0.004f, wz, sc, yaw, tilt, sq, rough, r, g, b, 0.0f});
            }

            // 2. Fallen dry backyard twigs & bark splinters.
            if (insts[1].size() < 650u && rand01(rng) < (mud_edge ? 0.32f : 0.13f)) {
                const float wx = static_cast<float>(x) + 0.18f + rand01(rng) * 0.64f;
                const float wz = static_cast<float>(y) + 0.18f + rand01(rng) * 0.64f;
                const float sc = 0.042f + rand01(rng) * 0.042f;
                const float yaw = rand01(rng) * 6.2831853f;
                const float tilt = (rand01(rng) - 0.5f) * 0.12f;
                insts[1].push_back({wx, -0.002f, wz, sc, yaw, tilt, 1.0f, 0.84f, 0.24f, 0.16f, 0.10f, 1.0f});
            }

            // 3. Micro 3D grass sprouts fringing mud/sand borders.
            if (insts[2].size() < 800u && !mud_here && rand01(rng) < (mud_edge ? 0.36f : 0.08f)) {
                const float wx = static_cast<float>(x) + 0.15f + rand01(rng) * 0.70f;
                const float wz = static_cast<float>(y) + 0.15f + rand01(rng) * 0.70f;
                const float sc = 0.068f + rand01(rng) * 0.062f;
                const float yaw = rand01(rng) * 6.2831853f;
                const float g_var = 0.85f + rand01(rng) * 0.35f;
                insts[2].push_back({wx, -0.005f, wz, sc, yaw, 0.0f, 1.0f, 0.68f, 0.11f * g_var, 0.31f * g_var, 0.07f * g_var, 2.0f});
            }
        }
    }

    std::vector<DebrisVertex> meshes_v[3];
    std::vector<uint32_t> meshes_i[3];
    build_pebble_mesh(meshes_v[0], meshes_i[0]);
    build_twig_mesh(meshes_v[1], meshes_i[1]);
    build_grass_tuft_mesh(meshes_v[2], meshes_i[2]);

    for (int m = 0; m < 3; ++m) {
        if (hyper_debris_vao_[m] == 0u) gl::gen_vertex_arrays(1, &hyper_debris_vao_[m]);
        if (hyper_debris_vbo_[m] == 0u) gl::gen_buffers(1, &hyper_debris_vbo_[m]);
        if (hyper_debris_ibo_[m] == 0u) gl::gen_buffers(1, &hyper_debris_ibo_[m]);
        if (hyper_debris_inst_vbo_[m] == 0u) gl::gen_buffers(1, &hyper_debris_inst_vbo_[m]);

        gl::bind_vertex_array(hyper_debris_vao_[m]);
        gl::bind_buffer(gl::kArrayBuffer, hyper_debris_vbo_[m]);
        gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(meshes_v[m].size() * sizeof(DebrisVertex)),
                        meshes_v[m].data(), gl::kStaticDraw);
        gl::enable_vertex_attrib_array(0u);
        gl::vertex_attrib_pointer(0u, 3, gl::kFloat, gl::kFalse, sizeof(DebrisVertex),
                                  reinterpret_cast<const void*>(offsetof(DebrisVertex, px)));
        gl::enable_vertex_attrib_array(1u);
        gl::vertex_attrib_pointer(1u, 3, gl::kFloat, gl::kFalse, sizeof(DebrisVertex),
                                  reinterpret_cast<const void*>(offsetof(DebrisVertex, nx)));

        gl::bind_buffer(gl::kElementArrayBuffer, hyper_debris_ibo_[m]);
        gl::buffer_data(gl::kElementArrayBuffer, static_cast<gl::GLsizeiptr>(meshes_i[m].size() * sizeof(uint32_t)),
                        meshes_i[m].data(), gl::kStaticDraw);
        hyper_debris_index_count_[m] = static_cast<uint32_t>(meshes_i[m].size());

        gl::bind_buffer(gl::kArrayBuffer, hyper_debris_inst_vbo_[m]);
        gl::buffer_data(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(insts[m].size() * sizeof(DebrisInstance)),
                        insts[m].empty() ? nullptr : insts[m].data(), gl::kStaticDraw);
        hyper_debris_inst_count_[m] = static_cast<uint32_t>(insts[m].size());

        gl::enable_vertex_attrib_array(2u);
        gl::vertex_attrib_pointer(2u, 4, gl::kFloat, gl::kFalse, sizeof(DebrisInstance),
                                  reinterpret_cast<const void*>(offsetof(DebrisInstance, x)));
        gl::vertex_attrib_divisor(2u, 1u);
        gl::enable_vertex_attrib_array(3u);
        gl::vertex_attrib_pointer(3u, 4, gl::kFloat, gl::kFalse, sizeof(DebrisInstance),
                                  reinterpret_cast<const void*>(offsetof(DebrisInstance, yaw)));
        gl::vertex_attrib_divisor(3u, 1u);
        gl::enable_vertex_attrib_array(4u);
        gl::vertex_attrib_pointer(4u, 4, gl::kFloat, gl::kFalse, sizeof(DebrisInstance),
                                  reinterpret_cast<const void*>(offsetof(DebrisInstance, r)));
        gl::vertex_attrib_divisor(4u, 1u);
    }
    gl::bind_vertex_array(0u);
    gl::bind_buffer(gl::kArrayBuffer, 0u);
    hyper_debris_grid_w_ = gw;
    hyper_debris_grid_h_ = gh;
    hyper_debris_grid_hash_ = h;
#endif
}

void Renderer3D::draw_hyper_debris(const float view_proj[16], const float light_vp[16], const float camera_pos[3],
                                   const float key_dir[3], const float key_color[3], const float fill_dir[3],
                                   const float fill_color[3], const float sky_color[3], const float ground_color[3],
                                   float shadow_texel, float shadow_strength, bool use_shadow,
                                   gl::GLuint shadow_tex, float time_sec) {
#if defined(__EMSCRIPTEN__)
    (void)view_proj; (void)light_vp; (void)camera_pos; (void)key_dir; (void)key_color;
    (void)fill_dir; (void)fill_color; (void)sky_color; (void)ground_color;
    (void)shadow_texel; (void)shadow_strength; (void)use_shadow; (void)shadow_tex; (void)time_sec;
#else
    if (!hyper_debris_prog_) return;
    gl::disable(gl::kBlend);
    gl::enable(gl::kDepthTest);
    gl::depth_mask(gl::kTrue);
    gl::depth_func(gl::kLess);
    gl::disable(gl::kCullFace);

    hyper_debris_prog_.use();
    hyper_debris_prog_.set_mat4("u_viewProj", view_proj);
    hyper_debris_prog_.set_mat4("u_lightViewProj", light_vp);
    hyper_debris_prog_.set_vec3("u_cameraPos", camera_pos);
    hyper_debris_prog_.set_vec3("u_keyDir", key_dir);
    hyper_debris_prog_.set_vec3("u_keyColor", key_color);
    hyper_debris_prog_.set_vec3("u_fillDir", fill_dir);
    hyper_debris_prog_.set_vec3("u_fillColor", fill_color);
    hyper_debris_prog_.set_vec3("u_skyColor", sky_color);
    hyper_debris_prog_.set_vec3("u_groundColor", ground_color);
    hyper_debris_prog_.set_float("u_shadowTexel", shadow_texel);
    hyper_debris_prog_.set_float("u_shadowStrength", shadow_strength);
    hyper_debris_prog_.set_int("u_useShadowMap", use_shadow ? 1 : 0);
    hyper_debris_prog_.set_int("u_shadowMap", 3);
    hyper_debris_prog_.set_int("u_hdriTex", 7);
    hyper_debris_prog_.set_int("u_hasHdri", hyper_hdri_tex_ != 0u ? 1 : 0);
    hyper_debris_prog_.set_float("u_time", time_sec);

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
    hyper_debris_prog_.set_vec4_array("u_glows[0]", 8, glw_data);
    hyper_debris_prog_.set_vec3_array("u_glowColors[0]", 8, glw_col);
    hyper_debris_prog_.set_int("u_glowCount", glw_count);

    gl::active_texture(gl::kTexture3);
    gl::bind_texture(gl::kTexture2D, shadow_tex);
    if (hyper_hdri_tex_ != 0u) {
        gl::active_texture(gl::kTexture7);
        gl::bind_texture(gl::kTexture2D, hyper_hdri_tex_);
    }

    for (int m = 0; m < 3; ++m) {
        if (hyper_debris_vao_[m] == 0u || hyper_debris_inst_count_[m] == 0u || hyper_debris_index_count_[m] == 0u) continue;
        gl::bind_vertex_array(hyper_debris_vao_[m]);
        gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(hyper_debris_index_count_[m]),
                                    gl::kUnsignedInt, nullptr,
                                    static_cast<gl::GLsizei>(hyper_debris_inst_count_[m]));
    }
    gl::bind_vertex_array(0u);
    gl::active_texture(gl::kTexture0);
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
