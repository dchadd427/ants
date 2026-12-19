#include "ants_app/render3d/renderer_3d.hpp"
#include "volcano_rim.hpp"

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
    // Issue #375: reject NaN/Inf HDR samples before the 9x9 half-res bloom kernel expands them into a yellow box.
    if (!(c.r >= 0.0 && c.g >= 0.0 && c.b >= 0.0)) return vec3(0.0);
    c = min(c, vec3(12.0));
    if (u_extract == 0) return c;
    float y = dot(c,vec3(0.2126,0.7152,0.0722));
    // Warm optical halation extraction: keeps fire glow tight & photographic without lane washout.
    return c * vec3(1.08, 0.92, 0.74) * (smoothstep(1.12, 1.72, y) * max(y - 1.12, 0.0) / max(y, 0.001));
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

constexpr const char* kHyperToneFs = R"GLSL(
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_scene;
uniform sampler2D u_depth;
uniform sampler2D u_bloom;
uniform vec3 u_projection; // ortho depth span (zero for perspective), near, far
uniform vec2 u_pixel;
uniform float u_radius;
uniform vec3 u_sunScreen;  // dU, dV, dDist per 1.0 world tile toward sun
uniform float u_time;
float distanceAt(vec2 uv) {
    float d = texture(u_depth,uv).r;
    if (u_projection.x > 0.0) return d*u_projection.x;
    return u_projection.y*u_projection.z/mix(u_projection.z,u_projection.y,d);
}
// Phase 5: Dual-Scale Horizon GTAO (tight micro-contact + medium ground bounce) + 7-step Screen-Space Contact Shadows (SSCS).
vec3 computeContactOcclusion(vec2 uv) {
    float z = distanceAt(uv);
    vec2 slope = clamp(vec2(dFdx(z), dFdy(z)), vec2(-0.045), vec2(0.045));
    // Beyond the perspective focal plane adjacent pixels span too much depth for contact AO.
    if (u_projection.x == 0.0 && z >= 22.0) return vec3(1.0);
    // Static 4x4 Bayer phase prevents temporal shimmer during camera pans.
    ivec2 px = ivec2(mod(floor(uv / max(u_pixel, vec2(1e-6))), 4.0));
    float bayer = float((px.x + px.y * 4) % 16) / 16.0;
    float ang = 6.2831853 * bayer;
    float microOcc = 0.0;
    float macroOcc = 0.0;
    float microRad = clamp(u_radius * 0.42, 2.2, 6.8);
    float macroRad = clamp(u_radius * 1.45, 7.0, 24.0);
    const mat2 kGoldenRot = mat2(-0.73736888, 0.67549029, -0.67549029, -0.73736888);
    vec2 dir = vec2(cos(ang), sin(ang));
    for (int i = 0; i < 6; ++i) {
        float fi = (float(i) + 0.5) / 6.0;
        float sfi = sqrt(fi);
        // 1. Tight micro-crevice tap (2-6 px): pins ant feet, pizza crust, tin base & pebbles into soil with 0-px gap!
        vec2 offM = dir * (0.35 + 0.65 * sfi) * microRad;
        float dzM = z - distanceAt(clamp(uv + offM * u_pixel, vec2(0.001), vec2(0.999)));
        float rcM = 1.0 - smoothstep(0.09, 0.28, abs(dzM));
        float exM = dzM + dot(slope, offM);
        microOcc += smoothstep(0.005, 0.046, exM) * rcM * (1.0 - 0.25 * fi);
        // 2. Medium ambient cavity tap (7-24 px): soft bounce darkening under overhangs, anthills & food clusters.
        vec2 offL = dir * (0.42 + 0.58 * sfi) * macroRad;
        float dzL = z - distanceAt(clamp(uv + offL * u_pixel, vec2(0.001), vec2(0.999)));
        float rcL = 1.0 - smoothstep(0.24, 0.72, abs(dzL));
        float exL = dzL + dot(slope, offL);
        macroOcc += smoothstep(0.018, 0.125, exL) * rcL * (1.0 - 0.38 * fi);
        dir = kGoldenRot * dir;
    }
    float gtao = clamp(1.0 - microOcc * 0.170 - macroOcc * 0.117, 0.18, 1.0);

    // 3. 7-step Screen-Space Ray-Marched Sun Contact Shadows (eliminates 2-4 px shadow-map bias light gap!).
    float sunOccl = 0.0;
    float sunLen = length(u_sunScreen.xy);
    if (sunLen > 1e-5) {
        const float maxT = 0.28;
        for (int s = 0; s < 7; ++s) {
            float frac = (float(s) + 0.35 + 0.65 * bayer) / 7.0;
            float t = frac * maxT;
            vec2 suv = uv + u_sunScreen.xy * t;
            if (suv.x <= 0.001 || suv.x >= 0.999 || suv.y <= 0.001 || suv.y >= 0.999) break;
            float rayZ = z + u_sunScreen.z * t;
            float surfZ = distanceAt(suv);
            float delta = rayZ - surfZ;
            float hit = smoothstep(0.006, 0.024, delta) * (1.0 - smoothstep(0.14, 0.28, delta)) * (1.0 - 0.42 * frac);
            sunOccl = max(sunOccl, hit);
            if (sunOccl > 0.98) break;
        }
    }
    float sscs = 1.0 - sunOccl * 0.62;
    float occ = clamp(gtao * sscs, 0.14, 1.0);
    // Crisp neutral-cool outdoor sky shadow fill (zero terracotta/salmon shadow cast!).
    if (u_projection.x == 0.0) occ = mix(occ,1.0,smoothstep(15.0,22.0,z));
    return pow(vec3(occ), vec3(1.03, 1.00, 0.96));
}
)GLSL" R"GLSL(
// Troy Sobotka AgX Filmic tone-mapping (returns LINEAR [0,1] for single final sRGB encode -> deep blacks + creamy highlights!).
vec3 agxDefaultContrastApprox(vec3 x) {
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}
vec3 agxTone(vec3 val) {
    // Column-major GLSL matrices (transpose of row-major Troy Sobotka AgX inset/outset)
    const mat3 agx_mat = mat3(
        0.842479062253094,  0.0784335999999992, 0.0792237451477643,
        0.0423282422610123, 0.878468636469772,  0.0791661274605434,
        0.0423756549057051, 0.0784336,          0.879142973793104);
    const mat3 agx_mat_inv = mat3(
        1.19687900512017,  -0.0980208811401368, -0.0990297440797205,
       -0.0528968517574562, 1.15190312990417,   -0.0989611768448433,
       -0.0529716355144438,-0.0980434501171241,  1.15107367264116);
    val = max(val, vec3(1e-6));
    val = agx_mat * val;
    val = clamp((log2(val) - (-12.47393)) / (4.026069 - (-12.47393)), 0.0, 1.0);
    val = agxDefaultContrastApprox(val);
    val = clamp(agx_mat_inv * val, 0.0, 1.0);
    // Convert AgX sRGB-domain curve back to linear with cinema contrast boost in one pow (2.2 * 1.04 = 2.288).
    vec3 lin = pow(val, vec3(2.288));
    float l = dot(lin, vec3(0.2126, 0.7152, 0.0722));
    return clamp(mix(vec3(l), lin, 1.14), 0.0, 1.0);
}
vec3 film(vec2 uv, vec3 shade) {
    vec3 raw = texture(u_scene, uv).rgb;
    // Protect bright emissive flames & sparks from contact occlusion darkening.
    float emProt = smoothstep(1.30, 2.35, max(raw.r, max(raw.g, raw.b)));
    vec3 effShade = mix(shade, vec3(1.0), emProt);
    vec3 x = max(raw * effShade + texture(u_bloom, uv).rgb * 0.22, vec3(0.0));
    // Crisp ~5800K natural midday outdoor white balance (neutralizes reddish-warm bias!).
    x *= vec3(0.972, 1.000, 1.036);
    return agxTone(x * 1.46);
}
void main() {
    vec3 c = film(v_uv, computeContactOcclusion(v_uv));
    fragColor = vec4(c, dot(c, vec3(0.299, 0.587, 0.114)));
}
)GLSL";

constexpr const char* kHyperPostFs = R"GLSL(
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_tone;   // Pass A output: AO + bloom + AgX tone-mapped colour, alpha = luma
uniform sampler2D u_depth;
uniform vec3 u_projection;  // ortho depth span (zero for perspective), near, far
uniform vec2 u_pixel;
uniform float u_time;
uniform float u_lensScale;
uniform vec4 u_dustMotes[5]; // xy=uv pos, z=invRadSq, w=intensity
float distanceAt(vec2 uv) {
    float d = texture(u_depth,uv).r;
    if (u_projection.x > 0.0) return d*u_projection.x;
    return u_projection.y*u_projection.z/mix(u_projection.z,u_projection.y,d);
}
vec3 film(vec2 uv) { return texture(u_tone, uv).rgb; }
float filmLuma(vec2 uv) { return texture(u_tone, uv).a; }
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
)GLSL" R"GLSL(
void main() {
    vec2 dx = vec2(u_pixel.x, 0.0), dy = vec2(0.0, u_pixel.y);
    // FXAA 3.11 quality edge & subpixel anti-aliasing (reuses Pass A alpha luma; diagonal taps fetched only on edges!).
    vec4 c4  = texture(u_tone, v_uv);
    vec4 n4  = texture(u_tone, v_uv + dy);
    vec4 s4  = texture(u_tone, v_uv - dy);
    vec4 e4  = texture(u_tone, v_uv + dx);
    vec4 w4  = texture(u_tone, v_uv - dx);
    vec3 c = c4.rgb, n = n4.rgb, s = s4.rgb, e = e4.rgb, w = w4.rgb;
    float lC = c4.a, lN = n4.a, lS = s4.a, lE = e4.a, lW = w4.a;
    float lMin = min(lC, min(min(lN, lS), min(lE, lW)));
    float lMax = max(lC, max(max(lN, lS), max(lE, lW)));
    float lRange = lMax - lMin;

    vec3 aa = c;
    float edgeMask = 0.0;
    if (lRange >= max(0.0312, lMax * 0.10)) {
        float lNW = filmLuma(v_uv - dx + dy);
        float lNE = filmLuma(v_uv + dx + dy);
        float lSW = filmLuma(v_uv - dx - dy);
        float lSE = filmLuma(v_uv + dx - dy);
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
        float end1 = filmLuma(uv1) - lLocalAvg;
        float end2 = filmLuma(uv2) - lLocalAvg;
        bool reached1 = abs(end1) >= gScaled;
        bool reached2 = abs(end2) >= gScaled;
        for (int k = 0; k < 5; ++k) {
            if (reached1 && reached2) break;
            if (!reached1) { uv1 -= stepDir * 1.5; end1 = filmLuma(uv1) - lLocalAvg; reached1 = abs(end1) >= gScaled; }
            if (!reached2) { uv2 += stepDir * 1.5; end2 = filmLuma(uv2) - lLocalAvg; reached2 = abs(end2) >= gScaled; }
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
)GLSL" R"GLSL(        if (isHoriz) finalUv.y += finalOff * stepLen;
        else finalUv.x += finalOff * stepLen;
        aa = film(finalUv);
    }
    // Phase 5.5 contrast adaptive sharpening (CAS): min/max-limited plus kernel restores gameplay-zoom detail with
    // no ringing (amp -> 0 near clipping) and no FXAA-edge halos (edgeMask). Strength adapts 0.42 -> 0.35 with contrast.
    vec3 lo = min(c, min(min(w, e), min(n, s)));
    vec3 hi = max(c, max(max(w, e), max(n, s)));
    float casS = mix(0.42, 0.35, smoothstep(0.10, 0.45, luma(hi) - luma(lo)));
    vec3 amp = sqrt(clamp(min(lo, 1.0 - hi) / max(hi, vec3(0.001)), 0.0, 1.0));
    vec3 weight = -amp / mix(8.0, 5.0, casS) * (1.0 - edgeMask * 0.95);
    vec3 color = clamp((aa + weight * (n + s + w + e)) / (1.0 + 4.0 * weight), 0.0, 1.0);
)GLSL" R"GLSL(
    // National Geographic 100mm Macro Cinema Lens Pass:
    // 1. Optical edge & depth-based macro bokeh softening (skip depth fetches across the tack-sharp center!).
    vec2 lensP = (v_uv - vec2(0.5)) * vec2(1.14, 1.0);
    float lensR = length(lensP);
    float radialSoft = smoothstep(0.36, 0.94, lensR);
    float tiltBand = smoothstep(0.24, 0.56, abs(v_uv.y - 0.48));
    float distant = u_projection.x == 0.0 ? smoothstep(16.0,26.0,distanceAt(v_uv)) : 0.0;
    if (radialSoft > 0.001 || tiltBand > 0.001 || distant > 0.001) {
        float zCenter = distanceAt(vec2(0.5, 0.5));
        float zHere = distanceAt(v_uv);
        float depthFactor = smoothstep(0.35, 2.30, abs(zHere - zCenter));
        float opticalBlur = max(radialSoft * 0.84, tiltBand * (0.60 + 0.40 * depthFactor));
        float coc = clamp(max(opticalBlur,distant), 0.0, 1.0) * 3.4;
        if (coc > 0.22) {
            const vec2 kBokehTaps[8] = vec2[8](
                vec2(+0.216955, +0.124220),
                vec2(-0.422421, +0.095185),
                vec2(+0.319113, -0.458984),
                vec2(+0.088428, +0.655500),
                vec2(-0.576004, -0.480332),
                vec2(+0.828258, -0.038587),
                vec2(-0.635599, +0.639151),
                vec2(+0.039671, -0.967433)
            );
            vec2 tapScale = (coc * u_lensScale) * u_pixel;
            vec3 acc = color;
            float wsum = 1.0;
            for (int i = 0; i < 8; ++i) {
                vec2 suv = clamp(v_uv + kBokehTaps[i] * tapScale, vec2(0.001), vec2(0.999));
                float zs = distanceAt(suv);
                float sw = 1.0 - 0.52 * smoothstep(0.16, 0.62, zHere - zs);
                acc += film(suv) * sw;
                wsum += sw;
            }
            color = mix(color, acc / wsum, smoothstep(0.22, 0.95, coc));
        }
    }
    // 2. Subtle outer-corner lateral chromatic aberration (strictly r > 0.50, max ~1.25 px — pure 100mm optical glass!)
    float caW = smoothstep(0.48, 0.96, lensR);
    if (caW > 0.005) {
        vec2 caDir = normalize(lensP + vec2(1e-5)) * (caW * 1.25 * u_lensScale) * u_pixel;
        float rCh = film(clamp(v_uv + caDir, vec2(0.001), vec2(0.999))).r;
        float bCh = film(clamp(v_uv - caDir, vec2(0.001), vec2(0.999))).b;
        color.r = mix(color.r, rCh, 0.72 * caW);
        color.b = mix(color.b, bCh, 0.72 * caW);
    }
    // 3. Subtle sunlit floating pollen/dust motes drifting slowly across the backlit foreground macro lens plane.
    float dustAmt = 0.0;
    for (int dm = 0; dm < 5; ++dm) {
        vec4 m = u_dustMotes[dm];
        vec2 dp = (v_uv - m.xy) * vec2(1.7778, 1.0);
        dustAmt += smoothstep(1.35, 0.35, dot(dp, dp) * m.z) * m.w;
    }
    color = clamp(color + vec3(1.0, 0.90, 0.72) * dustAmt, 0.0, 1.0);
    // 4. Natural optical lens cos^4 vignette + ultra-fine cinema sensor grain (~0.8% luma).
    vec2 vp = v_uv * 2.0 - 1.0;
    color *= clamp(1.0 - 0.14 * dot(vp, vp), 0.78, 1.0);
    float grain = (hash12(gl_FragCoord.xy + vec2(fract(u_time * 11.7) * 173.0, fract(u_time * 5.3) * 97.0)) - 0.5) * 0.011;
    color = clamp(color + vec3(grain), 0.0, 1.0);
    fragColor = vec4(mix(color * 12.92, 1.055 * pow(color, vec3(1.0 / 2.4)) - 0.055,
                         step(vec3(0.0031308), color)), 1.0);
}
)GLSL";

constexpr const char* kHyperDebrisShadowVs = R"GLSL(
layout(location = 0) in vec3 a_pos;
layout(location = 2) in vec4 i_posScale;
layout(location = 3) in vec4 i_rotRough;
layout(location = 4) in vec4 i_colorKind;
uniform mat4 u_lightViewProj;
uniform float u_time;
void main() {
    float cy = cos(i_rotRough.x), sy = sin(i_rotRough.x);
    float ct = cos(i_rotRough.y), st = sin(i_rotRough.y);
    vec3 p = a_pos;
    p.y *= i_rotRough.z;
    if (i_colorKind.w > 1.5 && i_colorKind.w < 2.5) {
        p.x += sin(u_time * 2.1 + i_posScale.x * 1.9 + i_posScale.z * 1.3) * 0.14 * max(a_pos.y, 0.0);
    }
    vec3 pt = vec3(p.x, p.y * ct - p.z * st, p.y * st + p.z * ct);
    vec3 pr = vec3(pt.x * cy + pt.z * sy, pt.y, -pt.x * sy + pt.z * cy);
    gl_Position = u_lightViewProj * vec4(i_posScale.xyz + pr * i_posScale.w, 1.0);
}
)GLSL";

constexpr const char* kHyperDebrisShadowFs = R"GLSL(
void main() {}
)GLSL";

// GPU-Instanced 3D Micro-Debris Scatter shaders (organic pebbles, fallen twigs, micro grass sprouts, dirt clods).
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
out float v_localY;

void main() {
    float cy = cos(i_rotRough.x), sy = sin(i_rotRough.x);
    float ct = cos(i_rotRough.y), st = sin(i_rotRough.y);
    vec3 p = a_pos;
    p.y *= i_rotRough.z;
    // Gentle breeze sway on micro grass shoots (kind == 2).
    if (i_colorKind.w > 1.5 && i_colorKind.w < 2.5) {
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
    v_localY = pr.y * i_posScale.w;
    gl_Position = u_viewProj * vec4(wp, 1.0);
}
)GLSL";

constexpr const char* kHyperDebrisFs = R"GLSL(
in vec3 v_worldPos;
in vec3 v_normal;
in vec3 v_albedo;
in float v_rough;
in float v_kind;
in float v_localY;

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
    return texture(u_shadowMap, vec3(proj.xy, proj.z - 0.0005));
}

void main() {
    vec3 N = normalize(v_normal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(u_cameraPos - v_worldPos);
    // Specular AA so tiny 3D pebbles & grass shoots never shimmer in motion.
    vec3 dNx = dFdx(N), dNy = dFdy(N);
    float rough = sqrt(clamp(v_rough * v_rough + (dot(dNx, dNx) + dot(dNy, dNy)) * 0.55, 0.0144, 0.98));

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
    if (u_hasHdri != 0 && rough < 0.72) {
        vec3 R = reflect(-V, N);
        float hu = atan(R.z, R.x) * 0.15915494 + 0.5;
        float hv = acos(clamp(R.y, -1.0, 1.0)) * 0.31830989;
        vec3 hdri = textureLod(u_hdriTex, vec2(hu, hv), clamp(rough * 6.0, 1.0, 6.0)).rgb;
        hdri = hdri / (vec3(1.0) + hdri * 0.18);
        float fres = 0.04 + 0.96 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
        envSpec = hdri * fres * (1.0 - rough) * 0.45;
    }

    float baseAo = mix(0.56, 1.0, smoothstep(-0.005, 0.042, v_localY));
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
    const int stacks = 4;
    const int slices = 6;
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

void build_dirt_clod_mesh(std::vector<DebrisVertex>& verts, std::vector<uint32_t>& idx) {
    // Craggy irregular 3D backyard soil crumb / dirt clod with faceted ridges that catch raking sun.
    verts.clear();
    idx.clear();
    constexpr float kPi = 3.14159265f;
    const int stacks = 3;
    const int slices = 5;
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
            const float crag = 1.0f + 0.28f * std::sin(theta * 3.0f + phi * 2.1f) * sp
                             + 0.16f * std::cos(theta * 5.0f - phi * 1.7f);
            const float px = nx * crag * 1.15f;
            const float py = (ny * 0.52f + 0.36f) * crag;
            const float pz = nz * crag * 1.04f;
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

gl::GLuint upload_photo_array_4(const std::array<std::string, 4>& paths, bool srgb, bool* has_layer3_out) {
    DecodedImage imgs[4]{};
    int w = 0, h = 0;
    bool has_layer3 = true;
    for (size_t i = 0; i < 4; ++i) {
        std::vector<uint8_t> bytes;
        if (!read_file_bytes(paths[i], bytes) || !decode_png_rgba(bytes.data(), bytes.size(), imgs[i])) {
            if (i == 3u) {
                has_layer3 = false;
                imgs[3] = imgs[0];
                break;
            }
            return 0u;
        }
        if (i == 0u) {
            w = imgs[i].width;
            h = imgs[i].height;
        } else if (imgs[i].width != w || imgs[i].height != h) {
            if (i == 3u) {
                has_layer3 = false;
                imgs[3] = imgs[0];
                break;
            }
            return 0u;
        }
    }
    if (has_layer3_out != nullptr) *has_layer3_out = has_layer3;
    if (w <= 0 || h <= 0) return 0u;
    gl::GLuint tex = 0u;
    gl::gen_textures(1, &tex);
    if (tex == 0u) return 0u;
    gl::bind_texture(gl::kTexture2DArray, tex);
    gl::pixel_store_i(gl::kUnpackAlignment, 1);
    const gl::GLint internal_fmt = static_cast<gl::GLint>(srgb ? gl::kSrgb8Alpha8 : gl::kRgba8);
    gl::tex_image_3d(gl::kTexture2DArray, 0, internal_fmt, w, h, 4, 0, gl::kRgba, gl::kUnsignedByte, nullptr);
    for (int layer = 0; layer < 4; ++layer) {
        gl::tex_sub_image_3d(gl::kTexture2DArray, 0, 0, 0, layer, w, h, 1, gl::kRgba, gl::kUnsignedByte,
                             imgs[layer].rgba.data());
    }
    gl::generate_mipmap(gl::kTexture2DArray);
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinearMipmapLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_i(gl::kTexture2DArray, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kRepeat));
    gl::tex_parameter_f(gl::kTexture2DArray, gl::kTextureMaxAnisotropy, 8.0f);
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

// Issue #369: bombs, fire walls, bridges, power-ups, food and the invisible placement placeholder all toggle
// `static_solid` at runtime. The micro-debris scatter (pebbles / tufts / clods) must depend ONLY on the static map,
// otherwise planting or exploding a bomb changes the grid hash, forces a synchronous ~250k-instance rebuild (hitch)
// and visibly reshuffles the tiny plants next to the bomb. Runtime objects are therefore masked out of the solid bit.
static bool debris_static_solid(const ants::sim::TileCell& cell) noexcept {
    if (!cell.static_solid) return false;
    const uint16_t id = cell.interactive_id;
    if (cell.has_bomb() || ants::sim::is_original_bomb_tile(id) || cell.has_fire() || cell.has_reserved() ||
        cell.has_lunchbox() || id == ants::sim::TILE_BRIDGE4B || cell.has_any_bridge()) {
        return false;
    }
    if (cell.has_powerup() || (cell.is_food && !cell.is_empty_overlay())) return false;
    return true;
}

}  // namespace

// Translation/scale eyelids captured from the model's Blink clip (per-ant procedural blink overlay).
void Renderer3D::upload_eyelid_uniforms(const GlModelAsset& asset) {
    float lid_ids[kMaxEyelidBlinks * 4u] = {};
    float lid_open[kMaxEyelidBlinks * 12u] = {};
    float lid_closed[kMaxEyelidBlinks * 12u] = {};
    const std::vector<EyelidBlink>& lids = asset.eyelid_blinks();
    const size_t lid_n = std::min(lids.size(), kMaxEyelidBlinks);
    for (size_t i = 0; i < lid_n; ++i) {
        lid_ids[i * 4u + 0u] = static_cast<float>(lids[i].node);
        lid_ids[i * 4u + 1u] = static_cast<float>(lids[i].parent);
        for (size_t k = 0; k < 12u; ++k) {
            lid_open[i * 12u + k] = lids[i].open[k];
            lid_closed[i * 12u + k] = lids[i].closed[k];
        }
    }
    GlShaderProgram& prog = active_pbr();
    prog.set_int("u_lidCount", static_cast<int32_t>(lid_n));
    if (lid_n == 0u) return;
    prog.set_vec4_array("u_lidIds[0]", static_cast<gl::GLsizei>(kMaxEyelidBlinks), lid_ids);
    prog.set_vec4_array("u_lidOpen[0]", static_cast<gl::GLsizei>(kMaxEyelidBlinks * 3u), lid_open);
    prog.set_vec4_array("u_lidClosed[0]", static_cast<gl::GLsizei>(kMaxEyelidBlinks * 3u), lid_closed);
}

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
    const std::array<std::string, 4> albs = {dir + sep + "sand_albedo.png", dir + sep + "mud_albedo.png", dir + sep + "grass_albedo.png", dir + sep + "chitin_albedo.png"};
    const std::array<std::string, 4> nrms = {dir + sep + "sand_normal.png", dir + sep + "mud_normal.png", dir + sep + "grass_normal.png", dir + sep + "chitin_normal.png"};
    const std::array<std::string, 4> rhs  = {dir + sep + "sand_rh.png",     dir + sep + "mud_rh.png",     dir + sep + "grass_rh.png",     dir + sep + "chitin_rh.png"};
    bool c0 = false, c1 = false, c2 = false;
    hyper_photo_albedo_ = upload_photo_array_4(albs, true, &c0);
    hyper_photo_normal_ = upload_photo_array_4(nrms, false, &c1);
    hyper_photo_rh_     = upload_photo_array_4(rhs, false, &c2);
    hyper_has_chitin_photo_ = (c0 && c1 && c2);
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
        for (int i = 0; i < 4; ++i) {
            if (hyper_debris_vao_[i] != 0u) gl::delete_vertex_arrays(1, &hyper_debris_vao_[i]);
            if (hyper_debris_vbo_[i] != 0u) gl::delete_buffers(1, &hyper_debris_vbo_[i]);
            if (hyper_debris_ibo_[i] != 0u) gl::delete_buffers(1, &hyper_debris_ibo_[i]);
            if (hyper_debris_inst_vbo_[i] != 0u) gl::delete_buffers(1, &hyper_debris_inst_vbo_[i]);
        }
    }
    hyper_hdri_tex_ = hyper_photo_albedo_ = hyper_photo_normal_ = hyper_photo_rh_ = 0u;
    hyper_has_chitin_photo_ = false;
    for (int i = 0; i < 4; ++i) {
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
    GlShaderProgram& prog = active_pbr();
    prog.set_float("u_time", time_sec);
#if !defined(__EMSCRIPTEN__)
    // Always pin distinct texture units so sampler2D (u_hdriTex, u_pbrNoiseTex) never collides with sampler2DArray on unit 0.
    prog.set_int("u_hdriTex", 7);
    prog.set_int("u_photoAlbedoArr", 8);
    prog.set_int("u_photoNormalArr", 9);
    prog.set_int("u_photoRhArr", 10);
    prog.set_int("u_pbrNoiseTex", 11);
    const gl::GLuint noise_tex = terrain_.noise_tex();
    prog.set_int("u_hasNoiseTex", noise_tex != 0u ? 1 : 0);
    if (noise_tex != 0u) {
        gl::active_texture(gl::kTexture0 + 11u);
        gl::bind_texture(gl::kTexture2D, noise_tex);
    }
    if (!enabled) {
        prog.set_int("u_glowCount", 0);
        prog.set_int("u_hasHdri", 0);
        prog.set_int("u_hasPhotoTex", 0);
        prog.set_int("u_hasChitinTex", 0);
        gl::active_texture(gl::kTexture0);
        return;
    }
    prog.set_int("u_hasHdri", hyper_hdri_tex_ != 0u ? 1 : 0);
    const bool has_photo = hyper_photo_albedo_ != 0u && hyper_photo_normal_ != 0u && hyper_photo_rh_ != 0u;
    prog.set_int("u_hasPhotoTex", has_photo ? 1 : 0);
    prog.set_int("u_hasChitinTex", (has_photo && hyper_has_chitin_photo_) ? 1 : 0);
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
    prog.set_vec4_array("u_glows[0]", 8, glw_data);
    prog.set_vec3_array("u_glowColors[0]", 8, glw_col);
    prog.set_int("u_glowCount", glw_count);
#else
    (void)enabled;
#endif
}

void Renderer3D::ensure_hyper_debris_for_level(const ants::sim::Grid& grid) {
#if defined(__EMSCRIPTEN__)
    (void)grid;
#else
    const int32_t gw = static_cast<int32_t>(grid.width());
    const int32_t gh = static_cast<int32_t>(grid.height());
    if (gw <= 0 || gh <= 0 || !gl::loaded()) return;
    // The grid hash walks every cell, so re-check it at most once per second unless a chunk height bake landed
    // (height_revision changes) or the level size changed.
    const uint64_t height_rev = terrain_.height_revision();
    if (hyper_debris_vao_[0] != 0u && hyper_debris_grid_w_ == gw && hyper_debris_grid_h_ == gh &&
        height_rev == hyper_debris_height_rev_ && frame_id_ >= hyper_debris_check_frame_ &&
        frame_id_ - hyper_debris_check_frame_ < 60u) {
        return;
    }
    hyper_debris_check_frame_ = frame_id_;
    uint64_t h = UINT64_C(14695981039346656037);
    for (int32_t y = 0; y < gh; ++y) {
        for (int32_t x = 0; x < gw; ++x) {
            const auto& cell = grid.get_cell({x, y});
            h ^= static_cast<uint64_t>(cell.terrain_type) | (static_cast<uint64_t>(debris_static_solid(cell) ? 1u : 0u) << 8u);
            h *= UINT64_C(1099511628211);
        }
    }
    h ^= terrain_.height_revision();
    h ^= grid.volcano() ? UINT64_C(0x418418418) : UINT64_C(0);
    if (hyper_debris_vao_[0] != 0u && hyper_debris_grid_w_ == gw && hyper_debris_grid_h_ == gh && hyper_debris_grid_hash_ == h) {
        return;
    }
    std::string err;
    if (!hyper_debris_prog_ && !hyper_debris_prog_.compile("hyper_debris", kHyperDebrisVs, kHyperDebrisFs, &err)) {
        std::fprintf(stderr, "Hyperrealism debris shader unavailable: %s\n", err.c_str());
        return;
    }
    if (!hyper_debris_shadow_prog_ &&
        !hyper_debris_shadow_prog_.compile("hyper_debris_shadow", kHyperDebrisShadowVs, kHyperDebrisShadowFs, &err)) {
        std::fprintf(stderr, "Hyperrealism debris shadow shader unavailable: %s\n", err.c_str());
    }

    // Culled per-cell draws make level-wide coverage affordable, so the old row-order caps (which starved the
    // southern rows of big maps) are replaced by a global safety cap per kind.
    constexpr size_t kDebrisSafetyCap = 250000u;
    std::vector<DebrisInstance> insts[4];
    insts[0].reserve(4800u);
    insts[1].reserve(1400u);
    insts[2].reserve(2200u);
    insts[3].reserve(5600u);

    auto is_mud = [&](int32_t x, int32_t y) -> bool {
        if (!grid.in_bounds(x, y)) return false;
        const auto& c = grid.get_cell({x, y});
        return c.is_mud || c.surface_type == ants::sim::SurfaceType::Mud;
    };
    auto is_water = [&](int32_t x, int32_t y) -> bool {
        if (!grid.in_bounds(x, y)) return false;
        return grid.get_cell({x, y}).terrain_type == ants::sim::TERRAIN_WATER;
    };
    // Debris may straddle tile edges (no debris-free corridor along the grid); every spawn point is guarded so nothing
    // lands in a wall, a base footprint, water or slate. The rand01 call count per tile is unchanged (deterministic).
    auto placeable = [&](float wx, float wz) -> bool {
        const int32_t ix = static_cast<int32_t>(std::floor(wx));
        const int32_t iz = static_cast<int32_t>(std::floor(wz));
        if (!grid.in_bounds(ix, iz)) return false;
        const auto& c = grid.get_cell({ix, iz});
        return !debris_static_solid(c) && c.base_owner_team == 255u && c.terrain_type == ants::sim::TERRAIN_WALKABLE &&
               c.surface_type != ants::sim::SurfaceType::Slate;
    };
    auto near_anthill = [&](int32_t x, int32_t y) -> bool {
        for (int32_t dy = -3; dy <= 3; ++dy) {
            for (int32_t dx = -3; dx <= 3; ++dx) {
                if (!grid.in_bounds(x + dx, y + dy)) continue;
                if (grid.get_cell({x + dx, y + dy}).base_owner_team != 255u) return true;
            }
        }
        return false;
    };
    auto near_water_ring = [&](int32_t x, int32_t y) -> bool {
        for (int32_t dy = -2; dy <= 2; ++dy) {
            for (int32_t dx = -2; dx <= 2; ++dx) {
                if (std::abs(dx) <= 1 && std::abs(dy) <= 1) continue;
                if (is_water(x + dx, y + dy)) return true;
            }
        }
        return false;
    };
    // Smooth low-frequency cluster field -> large smooth open dirt zones + organic irregular pebble clusters!
    auto cluster_noise = [](float fx, float fy) -> float {
        auto v2 = [](int32_t ix, int32_t iy) -> float {
            const uint32_t h0 = hash_u32(static_cast<uint32_t>(ix) * 374761393u ^ static_cast<uint32_t>(iy) * 668265263u ^ 0x93d765u);
            return static_cast<float>(h0 & 0x00ffffffu) / static_cast<float>(0x01000000u);
        };
        const int32_t ix = static_cast<int32_t>(std::floor(fx));
        const int32_t iy = static_cast<int32_t>(std::floor(fy));
        const float tx = fx - static_cast<float>(ix);
        const float ty = fy - static_cast<float>(iy);
        const float ux = tx * tx * (3.0f - 2.0f * tx);
        const float uy = ty * ty * (3.0f - 2.0f * ty);
        const float a = v2(ix, iy) * (1.0f - ux) + v2(ix + 1, iy) * ux;
        const float b = v2(ix, iy + 1) * (1.0f - ux) + v2(ix + 1, iy + 1) * ux;
        return a * (1.0f - uy) + b * uy;
    };

    for (int32_t y = 1; y < gh - 1; ++y) {
        for (int32_t x = 1; x < gw - 1; ++x) {
            const auto& cell = grid.get_cell({x, y});
            if (grid.canyon() && cell.elevation == 0) continue;
            if (cell.base_owner_team != 255u || debris_static_solid(cell)) continue;
            if (cell.terrain_type != ants::sim::TERRAIN_WALKABLE) continue;
            if (cell.surface_type == ants::sim::SurfaceType::Slate) continue;
            const bool shore = is_water(x - 1, y) || is_water(x + 1, y) || is_water(x, y - 1) || is_water(x, y + 1);

            uint32_t rng = hash_u32(static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ 0x51a7c3u);
            if (shore) {
                for (int k = 0; k < 12; ++k) {
                    const float wx = static_cast<float>(x) + 0.08f + rand01(rng) * 0.84f;
                    const float wz = static_cast<float>(y) + 0.08f + rand01(rng) * 0.84f;
                    const float gy = terrain_.sample_hyper_height(wx, wz);
                    if (gy < kHyperWaterY || gy > 0.03f) continue;
                    const bool clod = k % 3 == 0;
                    auto& batch = insts[clod ? 3 : 0];
                    if (batch.size() >= kDebrisSafetyCap) continue;
                    const float sc = 0.022f + rand01(rng) * 0.056f;
                    const float tone = 0.055f + 0.085f * rand01(rng);
                    const float wet = clod ? 0.16f + 0.14f * rand01(rng) : 0.12f + 0.12f * rand01(rng);
                    batch.push_back({wx, gy - sc * 0.18f, wz, sc, rand01(rng) * 6.28f, rand01(rng) * 0.46f,
                                     0.64f + 0.36f * rand01(rng), wet, tone, tone * (clod ? 0.64f : 0.90f),
                                     tone * (clod ? 0.40f : 0.82f), clod ? 3.0f : 0.0f});
                }
                continue;
            }
            const bool mud_here = (cell.is_mud || cell.surface_type == ants::sim::SurfaceType::Mud);
            const bool mud_edge = !mud_here && (is_mud(x - 1, y) || is_mud(x + 1, y) || is_mud(x, y - 1) || is_mud(x, y + 1));
            const bool water_bank = !mud_here && near_water_ring(x, y);
            const bool hill_ring = !mud_here && near_anthill(x, y);

            const float fx = static_cast<float>(x);
            const float fy = static_cast<float>(y);
            const float c_field = cluster_noise(fx * 0.21f + 3.1f, fy * 0.21f + 7.4f) * 0.65f
                                + cluster_noise(fx * 0.48f + 11.2f, fy * 0.48f + 2.9f) * 0.35f;

            // 1. Multi-scale 3D gravel & pebble clusters (diverse sedimentary/granite/sandstone/quartz hues).
            const float cluster_prob = (mud_edge || water_bank) ? (c_field > 0.36f ? 0.68f : 0.16f)
                                     : (hill_ring ? (c_field > 0.40f ? 0.56f : 0.14f)
                                     : (mud_here ? 0.06f : (c_field > 0.52f ? 0.46f : 0.10f)));
            if (insts[0].size() < kDebrisSafetyCap && rand01(rng) < cluster_prob) {
                const float cx = fx + rand01(rng);
                const float cz = fy + rand01(rng);
                const int cl_n = 2 + static_cast<int>(rand01(rng) * 5.0f);
                for (int k = 0; k < cl_n && insts[0].size() < kDebrisSafetyCap; ++k) {
                    const float ang = rand01(rng) * 6.2831853f;
                    const float dist = (k == 0) ? 0.0f : (0.04f + rand01(rng) * 0.26f);
                    const float wx = cx + std::cos(ang) * dist;
                    const float wz = cz + std::sin(ang) * dist;
                    const float s_rnd = rand01(rng);
                    if (!placeable(wx, wz)) continue;
                    const float scale_mul = (k == 0) ? (0.85f + s_rnd * 1.05f) : (0.36f + s_rnd * s_rnd * 0.95f);
                    const float sc = 0.044f * scale_mul;
                    const float yaw = rand01(rng) * 6.2831853f;
                    const float tilt = (rand01(rng) - 0.5f) * 0.38f;
                    const float sq = 0.46f + rand01(rng) * 0.48f;
                    const float rough = (mud_here || mud_edge) ? (0.28f + rand01(rng) * 0.24f) : (0.58f + rand01(rng) * 0.30f);
                    const float tone = rand01(rng);
                    float r = 0.44f, g = 0.37f, b = 0.29f;
                    if (tone < 0.28f) { r = 0.28f; g = 0.27f; b = 0.26f; }       // dark granite/slate pebble
                    else if (tone < 0.64f) { r = 0.46f; g = 0.40f; b = 0.32f; }  // earthy sandstone
                    else { r = 0.60f; g = 0.56f; b = 0.48f; }                    // pale quartz gravel
                    if (mud_here || mud_edge) { r *= 0.62f; g *= 0.58f; b *= 0.54f; }
                    const float gy = terrain_.sample_hyper_height(wx, wz) - 0.006f;
                    insts[0].push_back({wx, gy, wz, sc, yaw, tilt, sq, rough, r, g, b, 0.0f});
                }
            }

            // 2. Fallen backyard twigs, bark splinters & dry golden straw stalks.
            const float twig_prob = (mud_edge || water_bank || hill_ring) ? (c_field > 0.38f ? 0.36f : 0.10f)
                                  : (mud_here ? 0.05f : (c_field > 0.54f ? 0.22f : 0.04f));
            if (insts[1].size() < kDebrisSafetyCap && rand01(rng) < twig_prob) {
                const float wx = fx + rand01(rng);
                const float wz = fy + rand01(rng);
                if (placeable(wx, wz)) {
                const bool is_straw = rand01(rng) < 0.42f;
                const float sc = is_straw ? (0.048f + rand01(rng) * 0.046f) : (0.046f + rand01(rng) * 0.052f);
                const float yaw = rand01(rng) * 6.2831853f;
                const float tilt = (rand01(rng) - 0.5f) * 0.16f;
                const float gy = terrain_.sample_hyper_height(wx, wz) - 0.002f;
                const float tr = is_straw ? 0.46f : 0.25f;
                const float tg = is_straw ? 0.38f : 0.19f;
                const float tb = is_straw ? 0.21f : 0.12f;
                insts[1].push_back({wx, gy, wz, sc, yaw, tilt, is_straw ? 0.62f : 1.0f, 0.86f, tr, tg, tb, 1.0f});
                }
            }

            // 3. Miniature 3D grass blades & moss/clover sprigs tucked along banks, edges & dirt patches.
            const float grass_prob = (mud_edge || water_bank) ? (c_field > 0.32f ? 0.52f : 0.16f)
                                   : (hill_ring ? (c_field > 0.42f ? 0.34f : 0.08f)
                                   : (mud_here ? 0.0f : (c_field > 0.58f ? 0.24f : 0.04f)));
            if (insts[2].size() < kDebrisSafetyCap && !mud_here && rand01(rng) < grass_prob) {
                const float wx = fx + rand01(rng);
                const float wz = fy + rand01(rng);
                if (placeable(wx, wz)) {
                const float sc = 0.068f + rand01(rng) * 0.078f;
                const float yaw = rand01(rng) * 6.2831853f;
                const float g_var = 0.76f + rand01(rng) * 0.36f;
                const bool dry_blade = rand01(rng) < 0.24f;
                const float gy = terrain_.sample_hyper_height(wx, wz) - 0.006f;
                const float gr = (dry_blade ? 0.28f : 0.11f) * g_var;
                const float gg = (dry_blade ? 0.25f : 0.24f) * g_var;
                const float gb = (dry_blade ? 0.12f : 0.07f) * g_var;
                insts[2].push_back({wx, gy, wz, sc, yaw, 0.0f, 1.0f, 0.70f, gr, gg, gb, 2.0f});
                }
            }

            // 4. Layered 3D dirt clods / soil crumbs matched to local dry/wet earth so they rise right out of the ground!
            const float clod_prob = mud_here ? 0.34f : ((mud_edge || hill_ring) ? 0.78f : 0.62f);
            if (insts[3].size() < kDebrisSafetyCap && rand01(rng) < clod_prob) {
                const int clod_n = 2 + static_cast<int>(rand01(rng) * 3.5f);
                for (int k = 0; k < clod_n && insts[3].size() < kDebrisSafetyCap; ++k) {
                    const float wx = fx - 0.10f + rand01(rng) * 1.20f;
                    const float wz = fy - 0.10f + rand01(rng) * 1.20f;
                    if (!placeable(wx, wz)) continue;
                    const float s_rnd = rand01(rng);
                    const float sc = 0.026f + s_rnd * s_rnd * 0.056f;
                    const float yaw = rand01(rng) * 6.2831853f;
                    const float tilt = (rand01(rng) - 0.5f) * 0.42f;
                    const float sq = 0.48f + rand01(rng) * 0.46f;
                    const float tv = 0.86f + rand01(rng) * 0.26f;
                    float cr = (mud_here ? 0.16f : 0.43f) * tv;
                    float cg = (mud_here ? 0.13f : 0.37f) * tv;
                    float cb = (mud_here ? 0.10f : 0.29f) * tv;
                    if (mud_edge) { cr *= 0.78f; cg *= 0.76f; cb *= 0.74f; }
                    const float rough = mud_here ? 0.42f : (0.84f + rand01(rng) * 0.12f);
                    const float gy = terrain_.sample_hyper_height(wx, wz) - sc * 0.22f;
                    insts[3].push_back({wx, gy, wz, sc, yaw, tilt, sq, rough, cr, cg, cb, 3.0f});
                }
            }
        }
    }
    if (grid.volcano()) {
        // VOLCANO.LVL (#418): no grass or straw on the basalt terraces; pebbles and clods become dark
        // vesicular basalt and scoria with the odd rust-red cinder.
        insts[1].clear();
        insts[2].clear();
        for (int m : {0, 3}) {
            // Nothing floats past the rounded rim (volcano_rim.hpp).
            insts[m].erase(std::remove_if(insts[m].begin(), insts[m].end(),
                                          [](const DebrisInstance& d) { return volcano_rim_field(d.x, d.z) < 0.62f; }),
                           insts[m].end());
            for (DebrisInstance& d : insts[m]) {
                const float luma = 0.299f * d.r + 0.587f * d.g + 0.114f * d.b;
                const uint32_t s = hash_u32(static_cast<uint32_t>(d.x * 977.0f) ^ static_cast<uint32_t>(d.z * 613.0f));
                const bool cinder = (s & 7u) == 0u;
                const float v = 0.030f + 0.32f * luma;
                d.r = cinder ? v * 1.9f : v;
                d.g = cinder ? v * 0.72f : v * 0.94f;
                d.b = cinder ? v * 0.50f : v * 0.92f;
                d.rough = std::max(d.rough, 0.78f);
            }
        }
    }

    // Bucket every kind into 8x8-tile cells (row-major) so draws can be culled to the view / shadow rectangle.
    const int32_t cells_x = (gw + 7) / 8;
    const int32_t cells_y = (gh + 7) / 8;
    const auto cell_key = [&](const DebrisInstance& d) -> uint32_t {
        const int32_t ix = std::clamp(static_cast<int32_t>(std::floor(d.x)), 0, gw - 1);
        const int32_t iz = std::clamp(static_cast<int32_t>(std::floor(d.z)), 0, gh - 1);
        return static_cast<uint32_t>((iz / 8) * cells_x + (ix / 8));
    };
    for (int m = 0; m < 4; ++m) {
        std::stable_sort(insts[m].begin(), insts[m].end(),
                         [&](const DebrisInstance& a, const DebrisInstance& b) { return cell_key(a) < cell_key(b); });
        std::vector<uint32_t>& starts = hyper_debris_cell_start_[m];
        starts.assign(static_cast<size_t>(cells_x) * static_cast<size_t>(cells_y) + 1u, 0u);
        for (const DebrisInstance& d : insts[m]) ++starts[static_cast<size_t>(cell_key(d)) + 1u];
        for (size_t i = 1; i < starts.size(); ++i) starts[i] += starts[i - 1u];
    }
    hyper_debris_cells_x_ = cells_x;
    hyper_debris_cells_y_ = cells_y;

    std::vector<DebrisVertex> meshes_v[4];
    std::vector<uint32_t> meshes_i[4];
    build_pebble_mesh(meshes_v[0], meshes_i[0]);
    build_twig_mesh(meshes_v[1], meshes_i[1]);
    build_grass_tuft_mesh(meshes_v[2], meshes_i[2]);
    build_dirt_clod_mesh(meshes_v[3], meshes_i[3]);

    for (int m = 0; m < 4; ++m) {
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
    hyper_debris_height_rev_ = height_rev;
#endif
}

void Renderer3D::draw_debris_cells(int kind, const float rect[4], bool shadow_pass) {
#if defined(__EMSCRIPTEN__)
    (void)kind; (void)rect; (void)shadow_pass;
#else
    const size_t m = static_cast<size_t>(kind);
    if (hyper_debris_vao_[m] == 0u || hyper_debris_inst_count_[m] == 0u || hyper_debris_index_count_[m] == 0u) return;
    const std::vector<uint32_t>& starts = hyper_debris_cell_start_[m];
    const int32_t cells_x = hyper_debris_cells_x_;
    const int32_t cells_y = hyper_debris_cells_y_;
    if (cells_x <= 0 || cells_y <= 0 || starts.size() != static_cast<size_t>(cells_x) * static_cast<size_t>(cells_y) + 1u) return;
    const int32_t gw = hyper_debris_grid_w_;
    const int32_t gh = hyper_debris_grid_h_;
    const auto to_cell = [](float v, int32_t extent) {
        return std::clamp(static_cast<int32_t>(std::floor(v)), 0, extent - 1) / 8;
    };
    if (rect[1] < 0.0f || rect[3] < 0.0f || rect[0] > static_cast<float>(gw) || rect[2] > static_cast<float>(gh)) return;
    const int32_t cx0 = to_cell(rect[0], gw), cx1 = to_cell(rect[1], gw);
    const int32_t cy0 = to_cell(rect[2], gh), cy1 = to_cell(rect[3], gh);
    gl::bind_vertex_array(hyper_debris_vao_[m]);
    gl::bind_buffer(gl::kArrayBuffer, hyper_debris_inst_vbo_[m]);
    const gl::GLsizei stride = static_cast<gl::GLsizei>(sizeof(DebrisInstance));
    const uint64_t tris_per_inst = hyper_debris_index_count_[m] / 3u;
    for (int32_t cy = cy0; cy <= cy1; ++cy) {
        const uint32_t first = starts[static_cast<size_t>(cy * cells_x + cx0)];
        const uint32_t last = starts[static_cast<size_t>(cy * cells_x + cx1) + 1u];
        if (last <= first) continue;
        // GL 3.3 has no baseInstance: re-point the per-instance attributes at the run's byte offset.
        const size_t base = static_cast<size_t>(first) * sizeof(DebrisInstance);
        gl::vertex_attrib_pointer(2u, 4, gl::kFloat, gl::kFalse, stride,
                                  reinterpret_cast<const void*>(base + offsetof(DebrisInstance, x)));
        gl::vertex_attrib_pointer(3u, 4, gl::kFloat, gl::kFalse, stride,
                                  reinterpret_cast<const void*>(base + offsetof(DebrisInstance, yaw)));
        gl::vertex_attrib_pointer(4u, 4, gl::kFloat, gl::kFalse, stride,
                                  reinterpret_cast<const void*>(base + offsetof(DebrisInstance, r)));
        gl::draw_elements_instanced(gl::kTriangles, static_cast<gl::GLsizei>(hyper_debris_index_count_[m]),
                                    gl::kUnsignedInt, nullptr, static_cast<gl::GLsizei>(last - first));
        if (shadow_pass) {
            ++stats_.shadow_draw_calls;
            stats_.shadow_triangles += tris_per_inst * (last - first);
        } else {
            stats_.main_triangles += tris_per_inst * (last - first);
        }
    }
    gl::bind_buffer(gl::kArrayBuffer, 0u);
#endif
}

void Renderer3D::draw_hyper_debris_shadow(const float light_vp[16], float time_sec, uint32_t kind_mask, const float rect[4]) {
#if defined(__EMSCRIPTEN__)
    (void)light_vp; (void)time_sec; (void)kind_mask; (void)rect;
#else
    if (!hyper_debris_shadow_prog_) return;
    gl::disable(gl::kCullFace);
    hyper_debris_shadow_prog_.use();
    hyper_debris_shadow_prog_.set_mat4("u_lightViewProj", light_vp);
    hyper_debris_shadow_prog_.set_float("u_time", time_sec);
    for (int m = 0; m < 4; ++m) {
        if ((kind_mask & (1u << static_cast<uint32_t>(m))) == 0u) continue;
        draw_debris_cells(m, rect, true);
    }
    gl::bind_vertex_array(0u);
#endif
}

void Renderer3D::draw_hyper_debris(const float view_proj[16], const float light_vp[16], const float camera_pos[3],
                                   const float key_dir[3], const float key_color[3], const float fill_dir[3],
                                   const float fill_color[3], const float sky_color[3], const float ground_color[3],
                                   float shadow_texel, float shadow_strength, bool use_shadow,
                                   gl::GLuint shadow_tex, float time_sec, const float rect[4]) {
#if defined(__EMSCRIPTEN__)
    (void)rect;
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

    for (int m = 0; m < 4; ++m) draw_debris_cells(m, rect, false);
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
        (!hyper_tone_prog_ && !hyper_tone_prog_.compile("hyper_tone", kHyperFullscreenVs, kHyperToneFs, &error)) ||
        (!hyper_post_prog_ && !hyper_post_prog_.compile("hyper_post", kHyperFullscreenVs, kHyperPostFs, &error))) {
        std::fprintf(stderr, "Hyperrealism preview unavailable: %s\n", error.c_str());
        hyperrealism_preview_ = false;
        return false;
    }

    gl::gen_framebuffers(1, &hyper_fbo_);
    if (!hyper_fbo_) return false;
    gl::gen_framebuffers(2, hyper_bloom_fbo_);
    gl::gen_framebuffers(1, &hyper_tone_fbo_);
    gl::gen_textures(1, &hyper_tone_tex_);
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
    if (ok) {
        ok = hyper_tone_fbo_ && hyper_tone_tex_;
        if (ok) {
            gl::bind_framebuffer(gl::kFramebuffer, hyper_tone_fbo_);
            attach(hyper_tone_tex_, w, h, false);
            ok = gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete;
        }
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

bool Renderer3D::ensure_hyper_upscale_fbo(int32_t w, int32_t h) {
    if (hyper_upscale_fbo_ != 0u && hyper_upscale_tex_ != 0u &&
        hyper_upscale_w_ == w && hyper_upscale_h_ == h) {
        return true;
    }
    if (gl::loaded()) {
        if (hyper_upscale_fbo_ != 0u) gl::delete_framebuffers(1, &hyper_upscale_fbo_);
        if (hyper_upscale_tex_ != 0u) gl::delete_textures(1, &hyper_upscale_tex_);
    }
    hyper_upscale_fbo_ = hyper_upscale_tex_ = 0u;
    hyper_upscale_w_ = hyper_upscale_h_ = 0;
    if (!gl::loaded() || w <= 0 || h <= 0) return false;

    gl::gen_framebuffers(1, &hyper_upscale_fbo_);
    gl::gen_textures(1, &hyper_upscale_tex_);
    if (hyper_upscale_fbo_ == 0u || hyper_upscale_tex_ == 0u) {
        if (hyper_upscale_fbo_ != 0u) gl::delete_framebuffers(1, &hyper_upscale_fbo_);
        if (hyper_upscale_tex_ != 0u) gl::delete_textures(1, &hyper_upscale_tex_);
        hyper_upscale_fbo_ = hyper_upscale_tex_ = 0u;
        return false;
    }
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, hyper_upscale_tex_);
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMinFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureMagFilter, static_cast<gl::GLint>(gl::kLinear));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapS, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_parameter_i(gl::kTexture2D, gl::kTextureWrapT, static_cast<gl::GLint>(gl::kClampToEdge));
    gl::tex_image_2d(gl::kTexture2D, 0, static_cast<gl::GLint>(gl::kRgba8),
                     w, h, 0, gl::kRgba, gl::kUnsignedByte, nullptr);
    gl::bind_framebuffer(gl::kFramebuffer, hyper_upscale_fbo_);
    gl::framebuffer_texture_2d(gl::kFramebuffer, gl::kColorAttachment0, gl::kTexture2D, hyper_upscale_tex_, 0);
    const bool ok = (gl::check_framebuffer_status(gl::kFramebuffer) == gl::kFramebufferComplete);
    gl::bind_texture(gl::kTexture2D, 0u);
    gl::bind_framebuffer(gl::kFramebuffer, 0u);
    if (!ok) {
        gl::delete_framebuffers(1, &hyper_upscale_fbo_);
        gl::delete_textures(1, &hyper_upscale_tex_);
        hyper_upscale_fbo_ = hyper_upscale_tex_ = 0u;
        return false;
    }
    hyper_upscale_w_ = w;
    hyper_upscale_h_ = h;
    return true;
}

void Renderer3D::destroy_hyper_hdr_fbo() noexcept {
    if (gl::loaded()) {
        if (hyper_fbo_ != 0u) {
            gl::delete_framebuffers(1, &hyper_fbo_);
            gl::delete_framebuffers(2, hyper_bloom_fbo_);
            if (hyper_tone_fbo_ != 0u) gl::delete_framebuffers(1, &hyper_tone_fbo_);
            if (hyper_tone_tex_ != 0u) gl::delete_textures(1, &hyper_tone_tex_);
            gl::delete_textures(1, &hyper_color_tex_);
            gl::delete_textures(1, &hyper_depth_tex_);
            gl::delete_textures(2, hyper_bloom_tex_);
        }
        if (hyper_upscale_fbo_ != 0u) gl::delete_framebuffers(1, &hyper_upscale_fbo_);
        if (hyper_upscale_tex_ != 0u) gl::delete_textures(1, &hyper_upscale_tex_);
    }
    hyper_fbo_ = hyper_color_tex_ = hyper_depth_tex_ = 0u;
    hyper_bloom_fbo_[0] = hyper_bloom_fbo_[1] = 0u;
    hyper_bloom_tex_[0] = hyper_bloom_tex_[1] = 0u;
    hyper_tone_fbo_ = hyper_tone_tex_ = 0u;
    hyper_upscale_fbo_ = hyper_upscale_tex_ = 0u;
    hyper_upscale_w_ = hyper_upscale_h_ = 0;
    hyper_w_ = hyper_h_ = 0;
    hyper_active_ = false;
}

void Renderer3D::composite_hyper_hdr(int32_t x, int32_t y, int32_t dst_w, int32_t dst_h, const LayoutRect& clip,
                                     float depth_span, float near_plane, float far_plane, float radius,
                                     const float view_proj[16], float cx, float cz, const float key_dir[3],
                                     float time_sec) {
    const float res_scale = static_cast<float>(hyper_h_) / static_cast<float>(std::max(1, dst_h));
    float sun_screen[3]{0.0f, 0.0f, 0.0f};
    if (view_proj != nullptr && key_dir != nullptr) {
        auto proj_pt = [&](float wx, float wy, float wz, float& u, float& v, float& dist) {
            const float px = view_proj[0] * wx + view_proj[4] * wy + view_proj[8] * wz + view_proj[12];
            const float py = view_proj[1] * wx + view_proj[5] * wy + view_proj[9] * wz + view_proj[13];
            const float pz = view_proj[2] * wx + view_proj[6] * wy + view_proj[10] * wz + view_proj[14];
            const float pw = view_proj[3] * wx + view_proj[7] * wy + view_proj[11] * wz + view_proj[15];
            const float inv_w = (std::fabs(pw) > 1e-6f) ? (1.0f / pw) : 1.0f;
            const float d = (pz * inv_w) * 0.5f + 0.5f;
            u = (px * inv_w) * 0.5f + 0.5f;
            v = (py * inv_w) * 0.5f + 0.5f;
            dist = (depth_span > 0.0f) ? (d * depth_span) : ((near_plane * far_plane) / (far_plane + (near_plane - far_plane) * d));
        };
        const float step = 0.25f;
        float u0 = 0.0f, v0 = 0.0f, d0 = 0.0f;
        float u1 = 0.0f, v1 = 0.0f, d1 = 0.0f;
        proj_pt(cx, 0.0f, cz, u0, v0, d0);
        proj_pt(cx + key_dir[0] * step, key_dir[1] * step, cz + key_dir[2] * step, u1, v1, d1);
        sun_screen[0] = (u1 - u0) / step;
        sun_screen[1] = (v1 - v0) / step;
        sun_screen[2] = (d1 - d0) / step;
    }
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
    // Pass A: contact occlusion + bloom + AgX tone mapping, evaluated exactly once per pixel into an RGBA16F target
    // (alpha = luma, so the AA stage never re-runs the tone curve per tap).
    gl::bind_framebuffer(gl::kFramebuffer, hyper_tone_fbo_);
    gl::viewport(0, 0, hyper_w_, hyper_h_);
    hyper_tone_prog_.use();
    hyper_tone_prog_.set_int("u_scene", 0);
    hyper_tone_prog_.set_int("u_depth", 1);
    hyper_tone_prog_.set_int("u_bloom", 2);
    hyper_tone_prog_.set_vec2("u_pixel", 1.0f / static_cast<float>(hyper_w_), 1.0f / static_cast<float>(hyper_h_));
    hyper_tone_prog_.set_vec3("u_projection", depth_span, near_plane, far_plane);
    hyper_tone_prog_.set_float("u_radius", radius * res_scale);
    hyper_tone_prog_.set_vec3("u_sunScreen", sun_screen);
    hyper_tone_prog_.set_float("u_time", time_sec);
    gl::bind_texture(gl::kTexture2D, hyper_color_tex_);
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2D, hyper_depth_tex_);
    gl::active_texture(gl::kTexture2);
    gl::bind_texture(gl::kTexture2D, hyper_bloom_tex_[1]);
    gl::draw_arrays(gl::kTriangles, 0, 3);

    // Precompute the 5 floating backlit pollen/dust motes once on CPU (eliminates 20 sin() calls per fragment).
    float dust_motes[20] = {};
    auto fract_f = [](float v) -> float { return v - std::floor(v); };
    for (int dm = 0; dm < 5; ++dm) {
        const float fi = static_cast<float>(dm);
        const float sx = fract_f(std::sin(fi * 91.7f + 12.3f) * 43758.5f);
        const float sy = fract_f(std::sin(fi * 47.3f + 5.1f) * 29137.3f);
        const float mx = fract_f(sx + time_sec * (0.012f + 0.004f * fi));
        const float my = fract_f(sy - time_sec * (0.007f + 0.002f * fi) + std::sin(time_sec * 0.6f + fi * 2.1f) * 0.015f);
        const float mrad = 0.010f + 0.007f * fract_f(fi * 0.37f);
        const float pulse = (0.55f + 0.45f * std::sin(time_sec * 1.1f + fi * 3.1f)) * 0.038f;
        dust_motes[dm * 4 + 0] = mx;
        dust_motes[dm * 4 + 1] = my;
        dust_motes[dm * 4 + 2] = 1.0f / (mrad * mrad);
        dust_motes[dm * 4 + 3] = pulse;
    }

    // Pass B: FXAA, contrast-adaptive sharpening, depth-of-field, chromatic aberration, dust, vignette and grain.
    // At native resolution (render_scale == 1.0), writes straight into FBO 0. When scaled (< 1.0), writes into a
    // lazy RGBA8 intermediate and upscales cleanly to native output via FSR 1 (EASU + RCAS) while 2D HUD stays native.
    const bool use_fsr = (hyper_w_ < dst_w || hyper_h_ < dst_h) &&
                         fsr1_prog_ && ensure_hyper_upscale_fbo(hyper_w_, hyper_h_);
    if (use_fsr) {
        gl::bind_framebuffer(gl::kFramebuffer, hyper_upscale_fbo_);
        gl::viewport(0, 0, hyper_w_, hyper_h_);
        gl::disable(gl::kScissorTest);
    } else {
        gl::bind_framebuffer(gl::kFramebuffer, 0u);
        gl::viewport(x, y, dst_w, dst_h);
        gl::enable(gl::kScissorTest);
        gl::scissor(clip.x, clip.y, clip.w, clip.h);
    }
    hyper_post_prog_.use();
    hyper_post_prog_.set_int("u_tone", 0);
    hyper_post_prog_.set_int("u_depth", 1);
    hyper_post_prog_.set_vec2("u_pixel", 1.0f / static_cast<float>(hyper_w_), 1.0f / static_cast<float>(hyper_h_));
    hyper_post_prog_.set_vec3("u_projection", depth_span, near_plane, far_plane);
    hyper_post_prog_.set_float("u_time", time_sec);
    hyper_post_prog_.set_float("u_lensScale", res_scale);
    hyper_post_prog_.set_vec4_array("u_dustMotes[0]", 5, dust_motes);
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, hyper_tone_tex_);
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2D, hyper_depth_tex_);
    gl::draw_arrays(gl::kTriangles, 0, 3);
    gl::active_texture(gl::kTexture2);
    gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture1);
    gl::bind_texture(gl::kTexture2D, 0u);
    gl::active_texture(gl::kTexture0);
    gl::bind_texture(gl::kTexture2D, 0u);
    if (use_fsr) {
        gl::enable(gl::kScissorTest);
        gl::scissor(clip.x, clip.y, clip.w, clip.h);
        draw_fsr1_upscale(hyper_upscale_tex_, hyper_w_, hyper_h_, x, y, dst_w, dst_h, 0.14f);
    } else {
        gl::use_program(0u);
    }
}

}  // namespace ants::app::render3d
