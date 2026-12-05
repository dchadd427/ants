// Shared GLSL 330 Core / 300 ES shaders for chunked 32x32 PBR terrain, recessed pond bed with caustics,
// translucent animated water surface, south-edge pond basin seal, and GPU chunk mask stitch/blur builder.
// Included strictly by terrain_3d.cpp (never carries a #version line; gl_shader.cpp prepends the platform header).

namespace {

constexpr const char* kMaskQuadVs = R"GLSL(
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

constexpr const char* kMaskStitchFs = R"GLSL(
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_mapTex;
uniform sampler2D u_atlasMask;
uniform vec2 u_mapSize;
uniform vec2 u_atlasGrid;
uniform vec2 u_worldMin;
uniform vec2 u_worldSpan;

void main() {
    vec2 wp = u_worldMin + v_uv * u_worldSpan;
    vec2 clampedWp = clamp(wp, vec2(0.001), u_mapSize - vec2(0.001));
    vec2 cell = floor(clampedWp);
    vec2 luv = fract(clampedWp);
    vec2 lo = vec2(0.5 / 64.0);
    vec2 hi = vec2(63.5 / 64.0);
    float idx = floor(texture(u_mapTex, (cell + 0.5) / u_mapSize).r * 255.0 + 0.5);
    float o = 1.0 / 64.0;
    vec2 ac = vec2(mod(idx, u_atlasGrid.x), floor(idx / u_atlasGrid.x));
    vec4 s0 = texture(u_atlasMask, (ac + clamp(luv + vec2(-o, -o), lo, hi)) / u_atlasGrid);
    vec4 s1 = texture(u_atlasMask, (ac + clamp(luv + vec2( o, -o), lo, hi)) / u_atlasGrid);
    vec4 s2 = texture(u_atlasMask, (ac + clamp(luv + vec2(-o,  o), lo, hi)) / u_atlasGrid);
    vec4 s3 = texture(u_atlasMask, (ac + clamp(luv + vec2( o,  o), lo, hi)) / u_atlasGrid);
    fragColor = 0.25 * (s0 + s1 + s2 + s3);
}
)GLSL";

constexpr const char* kMaskBlurFs = R"GLSL(
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_srcTex;
uniform vec2 u_step;
uniform vec2 u_clampMin;
uniform vec2 u_clampMax;
uniform vec2 u_uvScale;
uniform vec2 u_uvBias;
uniform int u_final;

void main() {
    vec2 baseUv = v_uv * u_uvScale + u_uvBias;
    vec2 accMS = vec2(0.0);
    float accB = 0.0;
    float accW = 0.0;
    float sumS = 0.0;
    float sumL = 0.0;
    float sumW = 0.0;
    for (int k = -9; k <= 9; ++k) {
        float fk = float(k);
        float ws = exp(-0.5 * (fk / 2.625) * (fk / 2.625));
        float wl = exp(-0.5 * (fk / 1.0125) * (fk / 1.0125));
        float ww = exp(-0.5 * (fk / 3.60) * (fk / 3.60));
        vec4 s = texture(u_srcTex, clamp(baseUv + u_step * fk, u_clampMin, u_clampMax));
        accMS += s.rg * ws;
        sumS += ws;
        accB += s.b * wl;
        sumL += wl;
        accW += s.a * ww;
        sumW += ww;
    }
    vec4 sm = vec4(accMS.x / sumS, accMS.y / sumS, accB / sumL, accW / sumW);
    if (u_final != 0) {
        vec2 uMS = clamp((sm.rg - 0.16) / 0.68, 0.0, 1.0);
        uMS = uMS * uMS * (3.0 - 2.0 * uMS);
        float uW = clamp((sm.a - 0.14) / 0.72, 0.0, 1.0);
        uW = uW * uW * (3.0 - 2.0 * uW);
        float uL = clamp((sm.b - 0.30) / 0.40, 0.0, 1.0);
        uL = uL * uL * (3.0 - 2.0 * uL);
        vec3 uS = vec3(uMS.x, uMS.y, uW);
        float ns = uS.x + uS.y + uS.z;
        float rem = max(0.0, 1.0 - uL);
        if (ns > rem && ns > 1e-4) uS *= rem / ns;
        sm = vec4(uS.x, uS.y, uL, uS.z);
    }
    fragColor = sm;
}
)GLSL";

constexpr const char* kTileGroundVs = R"GLSL(
layout(location = 0) in vec2 a_unitPos;
layout(location = 1) in vec4 a_chunkRect;
layout(location = 2) in float a_chunkLayer;
uniform mat4 u_viewProj;
uniform float u_yOffset;
out vec3 v_worldPos;
flat out vec2 v_chunkOrigin;
flat out float v_chunkLayer;

void main() {
    vec2 xz = a_chunkRect.xy + a_unitPos * a_chunkRect.zw;
    vec3 wp = vec3(xz.x, u_yOffset, xz.y);
    v_worldPos = wp;
    v_chunkOrigin = a_chunkRect.xy;
    v_chunkLayer = a_chunkLayer;
    gl_Position = u_viewProj * vec4(wp, 1.0);
}
)GLSL";

constexpr const char* kTileGroundFs = R"GLSL(
in vec3 v_worldPos;
flat in vec2 v_chunkOrigin;
flat in float v_chunkLayer;
uniform sampler2D u_atlasTex;
uniform sampler2D u_mapTex;
uniform sampler2DArray u_maskArray;
uniform sampler2D u_shadowMap;
uniform sampler2D u_fogTex;
uniform mat4 u_lightViewProj;
uniform vec2 u_mapSize;
uniform vec2 u_atlasGrid;
uniform float u_chunkHalo;
uniform float u_chunkSpan;
uniform float u_gridAlpha;
uniform float u_shadowStrength;
uniform float u_time;
uniform float u_shadowTexel;
uniform int u_pbrFloor;
uniform int u_useShadowMap;
uniform int u_waterPass;
uniform int u_fogEnabled;
uniform int u_isOrtho;
uniform vec3 u_cameraPos;
uniform vec4 u_flyoverFog;
uniform vec3 u_flyoverFogDist;
uniform vec3 u_viewDir;
uniform vec3 u_keyDir;
uniform vec3 u_fillDir;
uniform vec3 u_keyColor;
uniform vec3 u_fillColor;
uniform vec3 u_skyColor;
uniform vec3 u_groundColor;
uniform vec3 u_gridColor;
uniform vec4 u_lightMix;
uniform vec4 u_glows[8];
uniform vec3 u_glowColors[8];
uniform int u_glowCount;
uniform vec4 u_ripples[8];
uniform int u_rippleCount;
out vec4 fragColor;

vec3 tgToLinear(vec3 c) {
    return mix(c / 12.92, pow(max((c + 0.055) / 1.055, 0.0), vec3(2.4)), step(0.04045, c));
}
vec3 tgToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(max(c, 0.0), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
vec3 tgAces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
vec3 tgMod289(vec3 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
vec2 tgMod289_2(vec2 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
vec3 tgPerm(vec3 x) { return tgMod289(((x * 34.0) + 1.0) * x); }

float tgNoise(vec2 v) {
    const vec4 C = vec4(0.211324865405187, 0.366025403784439, -0.577350269189626, 0.024390243902439);
    vec2 i = floor(v + dot(v, C.yy));
    vec2 x0 = v - i + dot(i, C.xx);
    vec2 i1 = (x0.x > x0.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    vec4 x12 = x0.xyxy + C.xxzz;
    x12.xy -= i1;
    vec2 im = tgMod289_2(i);
    vec3 p = tgPerm(tgPerm(im.y + vec3(0.0, i1.y, 1.0)) + im.x + vec3(0.0, i1.x, 1.0));
    vec3 m = max(0.5 - vec3(dot(x0, x0), dot(x12.xy, x12.xy), dot(x12.zw, x12.zw)), 0.0);
    m = m * m;
    m = m * m;
    vec3 x = 2.0 * fract(p * C.www) - 1.0;
    vec3 h = abs(x) - 0.5;
    vec3 ox = floor(x + 0.5);
    vec3 a0 = x - ox;
    m *= 1.79284291400159 - 0.85373472095314 * (a0 * a0 + h * h);
    vec3 g;
    g.x = a0.x * x0.x + h.x * x0.y;
    g.yz = a0.yz * x12.xz + h.yz * x12.yw;
    return clamp(0.5 + 0.5 * (130.0 * dot(m, g)), 0.0, 1.0);
}

float tgFbm2(vec2 p) {
    mat2 rot = mat2(0.80, 0.60, -0.60, 0.80);
    vec2 p1 = rot * p;
    vec2 p2 = rot * p1 * 2.13 + vec2(17.3, 9.1);
    return tgNoise(p1) * 0.65 + tgNoise(p2) * 0.35;
}

vec4 sampleMaskRaw(vec2 wp) {
    vec2 uv = clamp((wp - v_chunkOrigin + vec2(u_chunkHalo)) / u_chunkSpan, vec2(0.002), vec2(0.998));
    return texture(u_maskArray, vec3(uv, v_chunkLayer));
}

vec4 sampleMask(vec2 wp) {
    vec2 mw = (vec2(tgNoise(wp * 1.65 + vec2(3.1, 1.7)), tgNoise(wp * 1.65 + vec2(11.4, 7.9))) - 0.5) * 0.16;
    return sampleMaskRaw(wp + mw);
}

float pbrMaskHeight(vec4 m) {
    float wM = m.r, wS = m.g, wL = m.b, wW = m.a;
    float wG = max(0.0, 1.0 - wM - wS - wL - wW);
    return wG * 0.22 - wM * 0.14 + wS * 0.30 + wL * 0.43 - wW * 0.55;
}

float tgDggx(float NoH, float a) {
    float a2 = a * a;
    float d = (NoH * NoH) * (a2 - 1.0) + 1.0;
    return a2 / (3.14159265 * d * d + 1e-5);
}

float tgHash(vec2 c) {
    return fract(sin(dot(c, vec2(127.1, 311.7))) * 43758.5453);
}

vec2 tgHash2(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

// Fast exact 2x2 jittered irregular gravel stones: returns vec4(mask, domeH, hueId, rimAo)
vec4 tgGravelLayer(vec2 q, float density) {
    vec2 qs = q - 0.5;
    vec2 ip = floor(qs);
    vec2 fp = fract(qs);
    float bestNorm = 8.0;
    float bestId = 0.0;
    for (int j = 0; j <= 1; ++j) {
        for (int i = 0; i <= 1; ++i) {
            vec2 nb = vec2(float(i), float(j));
            vec2 cid = ip + nb;
            vec2 h = tgHash2(cid);
            vec2 h2 = tgHash2(cid + vec2(37.2, 19.7));
            float present = step(1.0 - density, fract(h.y * 7.31 + h2.x * 3.17));
            if (present < 0.5) continue;
            vec2 dv = fp - (nb + (h - 0.5) * 0.48);
            float ang = h2.x * 6.28318;
            float cs = cos(ang), sn = sin(ang);
            vec2 rdv = vec2(dv.x * cs + dv.y * sn, (-dv.x * sn + dv.y * cs) * (1.0 + 0.55 * h2.y));
            float normD = length(rdv) / (0.14 + 0.20 * h.y);
            if (normD < bestNorm) {
                bestNorm = normD;
                bestId = fract(h.x * 3.71 + h2.y * 5.19);
            }
        }
    }
    float mask = smoothstep(1.05, 0.68, bestNorm);
    float dome = sqrt(max(0.0, 1.0 - min(bestNorm * bestNorm, 1.0))) * mask;
    float rimAo = smoothstep(0.74, 1.04, bestNorm) * (1.0 - smoothstep(1.04, 1.46, bestNorm));
    return vec4(mask, dome, bestId, rimAo);
}

vec3 tgGravelColor(float id) {
    if (id < 0.26) return vec3(0.50, 0.45, 0.39);
    if (id < 0.54) return vec3(0.24, 0.255, 0.285);
    if (id < 0.78) return vec3(0.41, 0.295, 0.195);
    return vec3(0.115, 0.110, 0.108);
}

vec4 tgMudBubble(vec2 luv, vec2 ctr, float maxR, float per, float ph, float t) {
    float cyc = fract(t / per + ph);
    if (cyc >= 0.44) return vec4(0.0);
    float u = cyc / 0.44;
    float edgeF = smoothstep(0.0, 0.08, min(min(luv.x, 1.0 - luv.x), min(luv.y, 1.0 - luv.y)));
    vec2 dv = luv - ctr;
    float d = length(dv);
    vec2 dir = dv / max(d, 1e-4);
    if (u < 0.54) {
        float g = pow(smoothstep(0.0, 0.54, u), 0.76);
        float q = d / max(maxR * (0.28 + 0.72 * g), 1e-4);
        float dome = sqrt(max(0.0, 1.0 - q * q));
        float inD = smoothstep(1.04, 0.86, q);
        float rim = exp(-pow((q - 1.05) / 0.18, 2.0));
        return vec4(dir * (inD * (q / max(dome, 0.22)) * (0.68 + 0.72 * g) - rim * 0.38) * edgeF,
                    (smoothstep(1.20, 0.12, q) * (0.55 + 0.45 * g) + rim * 0.28) * edgeF,
                    (rim * 0.34 - inD * dome * 0.22) * edgeF);
    }
    float p = (u - 0.54) / 0.46;
    float pit = smoothstep(maxR * 0.94, maxR * 0.16, d) * (1.0 - smoothstep(0.0, 0.54, p)) * edgeF;
    float r1 = mix(maxR * 0.68, maxR * 1.94, p);
    float r2 = mix(maxR * 0.32, maxR * 1.44, p);
    float w1 = maxR * 0.22;
    float w2 = maxR * 0.19;
    float e1 = exp(-pow((d - r1) / w1, 2.0)) * (1.0 - p) * (1.0 - p);
    float e2 = exp(-pow((d - r2) / w2, 2.0)) * (1.0 - p) * smoothstep(0.05, 0.22, p) * 0.78;
    float slope = (-(d - r1) / w1 * e1 - (d - r2) / w2 * e2) * 1.12;
    return vec4(dir * (slope - pit * 0.92 * smoothstep(0.0, maxR * 0.6, d)) * edgeF,
                clamp((e1 + e2) * 0.92 + pit * 0.38, 0.0, 1.0) * edgeF,
                pit * 0.78);
}

vec4 tgRiverPebble(vec2 luv, vec2 ctr, vec2 rad, float cs, float sn, vec2 wp) {
    vec2 dv = luv - ctr;
    vec2 rdv = vec2(dv.x * cs + dv.y * sn, -dv.x * sn + dv.y * cs);
    vec2 q = rdv / rad;
    float dist = length(q) + (tgNoise(wp * 9.5 + ctr * 11.0) - 0.5) * 0.11;
    float mask = smoothstep(1.04, 0.78, dist);
    float rimAo = smoothstep(0.84, 1.04, dist) * (1.0 - smoothstep(1.04, 1.42, dist));
    vec2 lG = (q / max(rad, vec2(0.02))) * mask * 0.105;
    return vec4(lG.x * cs - lG.y * sn, lG.x * sn + lG.y * cs, mask, rimAo);
}

vec2 tgRotUv(vec2 uv, float q) {
    if (q < 1.0) return uv;
    if (q < 2.0) return vec2(1.0 - uv.y, uv.x);
    if (q < 3.0) return vec2(1.0 - uv.x, 1.0 - uv.y);
    return vec2(uv.y, 1.0 - uv.x);
}

float tgSlateCrack(vec2 aBase, vec2 uv, float rotQ, vec2 wp) {
    vec2 warp = (vec2(tgNoise(wp * 4.2 + vec2(1.3, 5.7)), tgNoise(wp * 4.2 + vec2(8.9, 2.1))) - 0.5) * 0.15;
    vec2 cuv = clamp(tgRotUv(uv + warp, rotQ), vec2(0.5 / 32.0), vec2(31.5 / 32.0));
    float lum = dot(texture(u_atlasTex, (aBase + cuv) / u_atlasGrid).rgb, vec3(0.299, 0.587, 0.114));
    return smoothstep(0.545, 0.405, lum);
}

float sampleTileShadow(vec3 wp) {
    if (u_useShadowMap == 0) return 1.0;
    vec4 lp = u_lightViewProj * vec4(wp, 1.0);
    vec3 proj = lp.xyz / lp.w * 0.5 + 0.5;
    if (proj.x <= 0.002 || proj.x >= 0.998 || proj.y <= 0.002 || proj.y >= 0.998 || proj.z >= 0.999) return 1.0;
    float bias = 0.00075;
    vec2 stepUv = vec2(u_shadowTexel * 1.15);
    float vis = 0.0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            vec2 off = vec2(float(dx), float(dy)) * stepUv;
            vis += (proj.z - bias <= texture(u_shadowMap, proj.xy + off).r) ? 1.0 : 0.0;
        }
    }
    return vis / 9.0;
}

float sampleFogVis(vec2 wp) {
    if (u_fogEnabled == 0) return 1.0;
    float raw = texture(u_fogTex, clamp(wp / u_mapSize, vec2(0.001), vec2(0.999))).r;
    float n = tgNoise(wp * 2.8) - 0.5;
    return smoothstep(0.18, 0.72, raw + n * 0.20);
}

vec3 applyFlyoverHaze(vec3 col, vec3 wp) {
    if (u_flyoverFog.a <= 0.001) return col;
    float camDist = length(wp - u_cameraPos);
    float distHaze = smoothstep(u_flyoverFogDist.x, u_flyoverFogDist.y, camDist);
    float edgeD = min(min(wp.x, u_mapSize.x - wp.x), min(wp.z, u_mapSize.y - wp.z));
    float edgeHaze = smoothstep(u_flyoverFogDist.z, 0.15, edgeD);
    float haze = clamp(max(distHaze * 0.86, edgeHaze), 0.0, 1.0) * u_flyoverFog.a;
    return mix(col, u_flyoverFog.rgb, haze);
}

void main() {
    vec2 p = v_worldPos.xz;
    if (p.x < 0.0 || p.y < 0.0 || p.x >= u_mapSize.x || p.y >= u_mapSize.y) discard;

    float fogVis = sampleFogVis(p);
    if (u_fogEnabled != 0 && fogVis < 0.005) {
        if (u_waterPass == 2) discard;
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float fw = max(length(fwidth(p)), 1e-4);
    float aaFine = 1.0 - smoothstep(0.025, 0.095, fw);
    float aaPeb = 1.0 - smoothstep(0.040, 0.140, fw);
    float aaSpark = 1.0 - smoothstep(0.008, 0.030, fw);

    // Pass 1: recessed royal-sapphire pond bed with animated underwater caustics
    if (u_waterPass == 1) {
        float bNear = 0.25 * (
            sampleMaskRaw(p + vec2(0.45, 0.0)).a + sampleMaskRaw(p - vec2(0.45, 0.0)).a +
            sampleMaskRaw(p + vec2(0.0, 0.45)).a + sampleMaskRaw(p - vec2(0.0, 0.45)).a);
        float bFar = 0.25 * (
            sampleMaskRaw(p + vec2(1.15, 0.75)).a + sampleMaskRaw(p - vec2(1.15, 0.75)).a +
            sampleMaskRaw(p + vec2(-0.75, 1.15)).a + sampleMaskRaw(p - vec2(-0.75, 1.15)).a);
        float bedDepth = smoothstep(0.14, 0.96, bNear * 0.45 + bFar * 0.55);
        float bedMacro = tgFbm2(p * 0.72);
        float bedPeb = tgNoise(p * 2.1 + vec2(3.7, 1.9));
        vec2 wFlow = vec2(tgNoise(p * 0.55 + vec2(u_time * 0.14, -u_time * 0.09)),
                          tgNoise(p * 0.55 + vec2(4.7 - u_time * 0.11, 2.3 + u_time * 0.13)));
        float c1 = tgNoise(mat2(0.84, 0.54, -0.54, 0.84) * p * 1.05 + wFlow * 0.85 + vec2(u_time * 0.18, -u_time * 0.12));
        float c2 = tgNoise(mat2(0.56, -0.83, 0.83, 0.56) * p * 1.45 - wFlow * 0.70 + vec2(-u_time * 0.13, u_time * 0.17));
        float caust = smoothstep(0.50, 0.88, c1 * 0.55 + c2 * 0.45);
        vec3 shallowBed = mix(vec3(0.010, 0.042, 0.118), vec3(0.020, 0.068, 0.158), bedMacro * 0.65 + bedPeb * 0.35);
        vec3 deepBed = mix(vec3(0.001, 0.010, 0.066), vec3(0.004, 0.026, 0.128), bedMacro * 0.65 + bedPeb * 0.35);
        vec3 bedCol = mix(shallowBed, deepBed, bedDepth) +
                      mix(vec3(0.014, 0.074, 0.210), vec3(0.005, 0.042, 0.165), bedDepth) * caust * mix(0.56, 0.34, bedDepth);
        float keyLum = clamp(dot(u_keyColor, vec3(0.299, 0.587, 0.114)) * 0.34, 0.16, 1.08);
        vec3 outBed = applyFlyoverHaze(tgToSrgb(tgAces(bedCol * (0.68 + 0.72 * keyLum) * u_lightMix.z)), v_worldPos) * fogVis;
        fragColor = vec4(outBed, 1.0);
        return;
    }

    if (u_waterPass == 2 && sampleMaskRaw(p).a < 0.01) discard;

    vec4 m0 = sampleMask(p);
    float waterW = m0.a;
    if (u_waterPass == 0 && waterW > 0.54) discard;
    if (u_waterPass == 2 && waterW < 0.04) discard;

    vec2 cell = floor(p);
    vec2 localUv = fract(p);
    vec4 mapSample = texture(u_mapTex, (cell + 0.5) / u_mapSize);
    float rawIdx = floor(mapSample.r * 255.0 + 0.5);
    float scorchFlag = mapSample.g;
    float aCol = mod(rawIdx, u_atlasGrid.x);
    float aRow = floor(rawIdx / u_atlasGrid.x);
    vec2 pxUv = clamp(localUv, vec2(0.5 / 32.0), vec2(31.5 / 32.0));
    vec3 texSrgb = texture(u_atlasTex, (vec2(aCol, aRow) + pxUv) / u_atlasGrid).rgb;

    vec3 V = (u_isOrtho != 0) ? normalize(u_viewDir) : normalize(u_cameraPos - v_worldPos);
    float sh = sampleTileShadow(v_worldPos);
    vec3 albedo = vec3(0.25);
    vec3 N = vec3(0.0, 1.0, 0.0);
    float rough = 0.84;
    float specBoost = 0.04;

    // Pass 2: translucent animated pond water surface + foam + swimmer ripples
    if (u_waterPass == 2) {
        float wNear = 0.25 * (
            sampleMaskRaw(p + vec2(0.38, 0.0)).a + sampleMaskRaw(p - vec2(0.38, 0.0)).a +
            sampleMaskRaw(p + vec2(0.0, 0.38)).a + sampleMaskRaw(p - vec2(0.0, 0.38)).a);
        float wFar = 0.25 * (
            sampleMaskRaw(p + vec2(1.15, 0.80)).a + sampleMaskRaw(p - vec2(1.15, 0.80)).a +
            sampleMaskRaw(p + vec2(-0.80, 1.15)).a + sampleMaskRaw(p - vec2(-0.80, 1.15)).a);
        float wDeep = smoothstep(0.14, 0.96, wNear * 0.42 + wFar * 0.58);

        vec2 flow1 = p * 0.52 + vec2(u_time * 0.12, u_time * 0.08);
        float swell = tgNoise(flow1);
        vec2 rUv1 = mat2(0.80, 0.60, -0.60, 0.80) * p * 0.92 + vec2(-u_time * 0.16, u_time * 0.12) + vec2(swell, -swell) * 0.42;
        vec2 rUv2 = mat2(0.62, -0.78, 0.78, 0.62) * p * 1.58 + vec2(u_time * 0.20, -u_time * 0.14) + vec2(-swell, swell) * 0.32;
        float eW = 0.085;
        float hC = tgNoise(rUv1) * 0.65 + tgNoise(rUv2) * 0.35;
        float hX = tgNoise(rUv1 + vec2(eW, 0.0)) * 0.65 + tgNoise(rUv2 + vec2(eW, 0.0)) * 0.35;
        float hZ = tgNoise(rUv1 + vec2(0.0, eW)) * 0.65 + tgNoise(rUv2 + vec2(0.0, eW)) * 0.35;
        N = normalize(vec3((hC - hX) * 0.58, 1.0, (hC - hZ) * 0.58));

        vec3 shallowCol = vec3(0.004, 0.054, 0.168);
        vec3 midCol = vec3(0.002, 0.028, 0.162);
        vec3 deepCol = vec3(0.001, 0.013, 0.118);
        vec3 pondBase = mix(mix(shallowCol, midCol, smoothstep(0.0, 0.52, wDeep)), deepCol, smoothstep(0.42, 1.0, wDeep));
        float bankAo = mix(0.76, 1.0, smoothstep(0.06, 0.62, wNear));
        pondBase *= bankAo * (0.94 + 0.12 * hC);

        albedo = (u_pbrFloor != 0) ? pondBase : mix(tgToLinear(texSrgb), midCol, 0.28);

        float shoreWave = 0.03 * sin(u_time * 1.7 + tgNoise(p * 1.4) * 6.28318);
        float shoreBand = smoothstep(0.20, 0.46, waterW + shoreWave) * (1.0 - smoothstep(0.48, 0.72, waterW + shoreWave));
        float shoreBreak = smoothstep(0.36, 0.80, tgNoise(p * 2.5 + vec2(u_time * 0.20, -u_time * 0.16)));
        float foam = (u_pbrFloor != 0) ? (shoreBand * (0.20 + 0.80 * shoreBreak) * 0.16) : 0.0;

        for (int i = 0; i < 8; ++i) {
            if (i >= u_rippleCount) break;
            vec4 rp = u_ripples[i];
            float d = length(p - rp.xy);
            float maxR = max(rp.w, 0.55);
            if (d < maxR) {
                float collar = smoothstep(0.22, 0.05, d) * smoothstep(0.01, 0.04, d);
                float splashNoise = 0.48 + 0.52 * tgNoise(p * 7.5 + vec2(u_time * 1.4, -u_time * 1.1));
                float r1 = fract(u_time * 0.92 + rp.z) * maxR;
                float r2 = fract(u_time * 0.92 + rp.z + 0.5) * maxR;
                float ring1 = exp(-pow((d - r1) / 0.055, 2.0)) * (1.0 - r1 / maxR);
                float ring2 = exp(-pow((d - r2) / 0.055, 2.0)) * (1.0 - r2 / maxR);
                float wake = clamp(collar * splashNoise * 0.58 + (ring1 + ring2) * 0.78, 0.0, 1.0);
                foam = max(foam, wake);
                if (d > 0.02) {
                    vec2 rDir = (p - rp.xy) / d;
                    N = normalize(N + vec3(rDir.x, 0.0, rDir.y) * ((ring1 + ring2) * 0.28));
                }
            }
        }
        float shoreAlpha = smoothstep(0.03, 0.48, waterW);
        float outAlpha = shoreAlpha * mix(mix(0.22, 0.56, wDeep), 0.88, foam) * fogVis;

        float NoL = max(dot(N, u_keyDir), 0.0);
        float NoF = max(dot(N, u_fillDir), 0.0);
        float NoV = max(dot(N, V), 0.08);
        float fres = 0.012 + 0.20 * pow(1.0 - NoV, 5.0);
        vec3 H = normalize(u_keyDir + V);
        float spec = tgDggx(max(dot(N, H), 0.0), 0.14) * 0.026 * sh;
        vec3 lit = albedo * (u_keyColor * (NoL / max(u_keyDir.y, 0.28)) * mix(1.0 - u_shadowStrength * 0.85, 1.0, sh) * 0.38 +
                             u_skyColor * 0.24 * u_lightMix.x + u_fillColor * NoF * 0.15);
        lit += u_skyColor * vec3(0.18, 0.46, 1.0) * fres * 0.082 * u_lightMix.x + u_keyColor * spec;
        vec3 foamCol = mix(vec3(0.28, 0.62, 0.90), vec3(0.92, 0.97, 1.0), foam * 0.78);
        lit = mix(lit, foamCol * max(0.32, dot(u_keyColor, vec3(0.3, 0.5, 0.2)) * 0.34 + 0.28), foam * 0.84);
        for (int i = 0; i < 8; ++i) {
            if (i >= u_glowCount) break;
            vec4 glw = u_glows[i];
            float gd = length(p - glw.xy) / max(glw.z, 0.25);
            float flick = 0.86 + 0.14 * sin(u_time * 10.5 + float(i) * 2.3);
            lit += (albedo + vec3(0.06)) * u_glowColors[i] * exp(-gd * gd * 2.1) * glw.w * flick;
        }
        vec3 outCol = applyFlyoverHaze(tgToSrgb(tgAces(lit * 1.06 * u_lightMix.z)), v_worldPos);
        if (u_gridAlpha > 0.001) {
            vec2 gridD = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(1e-4));
            float line = 1.0 - clamp(min(gridD.x, gridD.y), 0.0, 1.0);
            outCol = mix(outCol, u_gridColor, clamp(line * u_gridAlpha * 0.75, 0.0, 0.55));
        }
        fragColor = vec4(outCol * fogVis, outAlpha);
        return;
    }

    // Pass 0: Opaque Land (PBR dirt/grass, bubbling mud, sand/river stones, slate flagstones)
    if (u_pbrFloor != 0) {
        float wM = m0.r, wS = m0.g, wL = m0.b;
        float wG = max(0.0, 1.0 - wM - wS - wL - waterW);
        float wSum = max(wG + wM + wS + wL, 1e-4);
        wG /= wSum; wM /= wSum; wS /= wSum; wL /= wSum;

        float broad = tgFbm2(p * 0.14 + vec2(5.3, 2.7));
        float patchTone = tgFbm2(p * 0.31 + vec2(13.1, 8.4));
        float macro = tgFbm2(p * 0.42);
        float med = tgFbm2(p * 2.6);
        float fine = mix(0.5, tgNoise(p * 14.5), aaFine);

        vec3 colDirt = vec3(0.0), colMud = vec3(0.0), colSand = vec3(0.0), colSlate = vec3(0.0);
        float mudWet = 0.0, crack = 0.0, dune = 0.5;
        vec4 gCoarse = vec4(0.0), gFine = vec4(0.0);
        float stoneHeight = 0.0, stoneMask = 0.0;
        if (wG > 0.005 || wL > 0.005) {
            crack = pow(clamp(1.0 - abs(2.0 * tgNoise(p * 4.4 + vec2(med * 1.15, -macro * 0.8)) - 1.0), 0.0, 1.0), 7.5) * aaPeb;
        }
        if (wG > 0.005 || wS > 0.005) {
            float gZone = smoothstep(0.22, 0.80, tgFbm2(p * 0.23 + vec2(21.7, 4.9)));
            if (aaPeb > 0.005) gCoarse = tgGravelLayer(p * 5.2, mix(0.28, 0.76, gZone));
            if (aaFine > 0.005) gFine = tgGravelLayer(p * 11.4 + vec2(7.3, 11.9), mix(0.38, 0.84, gZone));
            stoneHeight = gCoarse.y * aaPeb * 0.22 + gFine.y * aaFine * 0.10;
            stoneMask = clamp(gCoarse.x * aaPeb * 0.78 + gFine.x * aaFine * 0.36, 0.0, 1.0);
        }
        if (wG > 0.005) {
            float mottle = tgNoise(p * 1.15 + vec2(macro * 1.4, -broad * 1.2));
            float mulch = smoothstep(0.76, 0.91, fine) * aaFine;
            float edgeDist = min(min(p.x, u_mapSize.x - p.x), min(p.y, u_mapSize.y - p.y));
            float edgeMoss = smoothstep(3.8, 0.0, edgeDist) * smoothstep(0.42, 0.78, macro * 0.6 + med * 0.4);
            colDirt = mix(vec3(0.185, 0.130, 0.095), vec3(0.342, 0.248, 0.182), clamp(macro * 0.52 + med * 0.28 + broad * 0.20, 0.0, 1.0));
            colDirt = mix(colDirt, vec3(0.260, 0.240, 0.222), smoothstep(0.38, 0.78, patchTone) * 0.44);
            colDirt = mix(colDirt, vec3(0.405, 0.316, 0.236), smoothstep(0.56, 0.88, broad * 0.65 + mottle * 0.35) * 0.36);
            colDirt *= (0.91 + 0.16 * mottle);
            vec3 cCol = tgGravelColor(gCoarse.z) * (0.86 + 0.24 * gCoarse.y);
            vec3 fCol = mix(tgGravelColor(gFine.z), colDirt, 0.30) * (0.88 + 0.20 * gFine.y);
            colDirt *= (1.0 - gCoarse.w * aaPeb * 0.22 - gFine.w * aaFine * 0.12);
            colDirt = mix(colDirt, fCol, gFine.x * aaFine * 0.42);
            colDirt = mix(colDirt, cCol, gCoarse.x * aaPeb * 0.66);
            colDirt = mix(colDirt, vec3(0.135, 0.095, 0.070), mulch * 0.13 + crack * 0.13);
            colDirt = mix(colDirt, vec3(0.105, 0.195, 0.055), edgeMoss * 0.28) * (0.95 + 0.10 * fine);
        }
        if (wM > 0.005) {
            float mudFlow = tgNoise(p * 0.85 + vec2(3.7, 6.2));
            float mudSilt = tgNoise(p * 4.2 + vec2(mudFlow * 1.3, -macro * 0.9)) * aaPeb;
            mudWet = smoothstep(0.32, 0.78, tgNoise(p * 0.95 + vec2(9.1, 3.3)));
            colMud = mix(vec3(0.045, 0.050, 0.060), vec3(0.092, 0.100, 0.115), macro * 0.56 + mudFlow * 0.44);
            colMud = mix(colMud, vec3(0.112, 0.118, 0.130), smoothstep(0.62, 0.88, mudSilt) * 0.24);
            colMud *= mix(vec3(1.0), vec3(0.72, 0.75, 0.80), mudWet);
        }
        if (wS > 0.005) {
            dune = 0.5 + 0.5 * sin(p.x * 4.6 + p.y * 2.9 + macro * 4.2 + broad * 2.8);
            float sMulch = smoothstep(0.76, 0.91, fine) * aaFine;
            vec3 sandWarm = mix(vec3(0.52, 0.46, 0.39), vec3(0.73, 0.66, 0.57), dune * 0.34 + macro * 0.42 + broad * 0.24);
            colSand = mix(sandWarm, vec3(0.56, 0.53, 0.49), smoothstep(0.42, 0.80, patchTone) * 0.35) * (0.94 + 0.12 * fine);
            colSand *= (1.0 - gCoarse.w * aaPeb * 0.16);
            colSand = mix(colSand, mix(tgGravelColor(gFine.z), vec3(0.66, 0.62, 0.56), 0.45), gFine.x * aaFine * 0.30);
            colSand = mix(colSand, mix(tgGravelColor(gCoarse.z), vec3(0.68, 0.64, 0.58), 0.38), gCoarse.x * aaPeb * 0.44);
            colSand = mix(colSand, vec3(0.41, 0.36, 0.30), sMulch * 0.15);
        }
        if (wL > 0.005) {
            colSlate = mix(vec3(0.19, 0.20, 0.29), vec3(0.35, 0.36, 0.47), med * 0.65 + fine * 0.35);
            colSlate = mix(colSlate, vec3(0.10, 0.11, 0.16), crack * 0.30);
            colSlate = mix(colSlate, vec3(0.12, 0.20, 0.08), crack * smoothstep(0.45, 0.80, macro) * 0.26);
        }

        albedo = colDirt * wG + colMud * wM + colSand * wS + colSlate * wL;
        rough = wG * mix(0.89, 0.66, stoneMask * 0.60) + wM * mix(0.72, 0.44, mudWet) +
                wS * mix(0.83, 0.68, stoneMask * 0.45) + wL * 0.60;
        specBoost = wG * mix(0.020, 0.052, stoneMask * 0.55) + wM * mix(0.036, 0.102, mudWet) +
                    wS * mix(0.036, 0.056, stoneMask * 0.45) + wL * 0.075;

        float nearW = max(waterW, 0.25 * (
            sampleMaskRaw(p + vec2(0.18, 0.0)).a + sampleMaskRaw(p - vec2(0.18, 0.0)).a +
            sampleMaskRaw(p + vec2(0.0, 0.18)).a + sampleMaskRaw(p - vec2(0.0, 0.18)).a));
        float wetBank = smoothstep(0.02, 0.48, nearW);
        albedo *= mix(1.0, 0.76, wetBank);
        rough = mix(rough, 0.48, wetBank);
        specBoost = mix(specBoost, 0.10, wetBank);

        float eps = 0.055;
        float hC = pbrMaskHeight(m0);
        float hR = pbrMaskHeight(sampleMaskRaw(p + vec2(eps, 0.0)));
        float hU = pbrMaskHeight(sampleMaskRaw(p + vec2(0.0, eps)));
        float microH = (wG * (fine * 0.10 + stoneHeight * 0.95) + wS * (dune * 0.07 + stoneHeight * 0.65) + wL * fine * 0.09);
        vec2 dpx = dFdx(p), dpy = dFdy(p);
        float det = dpx.x * dpy.y - dpx.y * dpy.x;
        float dHx = dFdx(microH), dHy = dFdy(microH);
        vec2 microGrad = abs(det) > 1e-6
            ? clamp(vec2(dpy.y * dHx - dpx.y * dHy, -dpy.x * dHx + dpx.x * dHy) / det * (0.085 * aaPeb), vec2(-0.34), vec2(0.34))
            : vec2(0.0);
        N = normalize(vec3((hC - hR) * 1.65 - microGrad.x, 1.0, (hC - hU) * 1.65 - microGrad.y));
        if (wM > 0.01) {
            float eM = 0.16;
            float m0h = tgNoise(p * 0.85 + vec2(3.7, 6.2));
            float mXh = tgNoise((p + vec2(eM, 0.0)) * 0.85 + vec2(3.7, 6.2));
            float mZh = tgNoise((p + vec2(0.0, eM)) * 0.85 + vec2(3.7, 6.2));
            N = normalize(N + vec3((m0h - mXh) * 0.28, 0.0, (m0h - mZh) * 0.28) * wM);
        }

        float slope = clamp(length(N.xz), 0.0, 1.0);
        float ledgeFace = smoothstep(0.08, 0.45, wL) * (1.0 - smoothstep(0.56, 0.92, wL));
        float ledgeBaseAo = smoothstep(0.01, 0.16, wL) * (1.0 - smoothstep(0.22, 0.50, wL));
        albedo *= (1.0 - slope * 0.15 - ledgeBaseAo * 0.24);
        albedo = mix(albedo, vec3(0.145, 0.152, 0.215), ledgeFace * 0.38);

        if (((rawIdx > 8.5 && rawIdx < 12.5) || (rawIdx > 228.5 && rawIdx < 238.5)) && wM > 0.30) {
            float h1 = tgHash(cell + vec2(rawIdx * 0.13, 1.7));
            float h2 = tgHash(cell + vec2(3.1, rawIdx * 0.19));
            vec4 bub;
            if (abs(rawIdx - 11.0) < 0.5 || (rawIdx > 228.5 && rawIdx < 233.5)) {
                float per = 2.6 + h1 * 1.7;
                vec4 b1 = tgMudBubble(localUv, vec2(0.70 + (h1 - 0.5) * 0.10, 0.72 + (h2 - 0.5) * 0.10), 0.165, per, h2, u_time);
                vec4 b2 = tgMudBubble(localUv, vec2(0.26 + (h2 - 0.5) * 0.10, 0.26 + (h1 - 0.5) * 0.10), 0.135, per, fract(h2 + 0.43), u_time);
                bub = vec4(b1.xy + b2.xy, max(b1.z, b2.z), clamp(b1.w + b2.w, -0.25, 0.85));
            } else {
                bool lg = rawIdx > 9.5;
                bub = tgMudBubble(localUv, vec2(0.49 + (h1 - 0.5) * 0.16, 0.50 + (h2 - 0.5) * 0.16), lg ? 0.23 : 0.18, (lg ? 2.8 : 2.3) + h1 * 1.8, h2, u_time);
            }
            N = normalize(N + vec3(bub.x, 0.0, bub.y) * (0.52 * wM));
            albedo *= mix(1.0, clamp(1.0 - bub.w * 0.32, 0.68, 1.14), wM);
            albedo = mix(albedo, vec3(0.122, 0.133, 0.152), max(0.0, -bub.w) * 0.72 * wM);
            rough = mix(rough, 0.42, bub.z * wM);
            specBoost = mix(specBoost, 0.105, bub.z * wM);
        }

        if (rawIdx > 57.5 && rawIdx < 59.5 && wS > 0.30) {
            vec4 s1 = rawIdx < 58.5
                ? tgRiverPebble(localUv, vec2(0.80, 0.77), vec2(0.125, 0.100), -0.11, 0.99, p)
                : tgRiverPebble(localUv, vec2(0.69, 0.30), vec2(0.175, 0.112), -0.57, 0.82, p);
            vec4 s2 = rawIdx < 58.5
                ? tgRiverPebble(localUv, vec2(0.66, 0.58), vec2(0.068, 0.044), 0.32, 0.95, p)
                : tgRiverPebble(localUv, vec2(0.26, 0.82), vec2(0.145, 0.082), -0.99, 0.06, p);
            float pMask = clamp(max(s1.z, s2.z) * wS, 0.0, 1.0);
            float pAo = clamp(max(s1.w, s2.w) * (1.0 - pMask) * wS, 0.0, 1.0);
            vec3 pebCol = mix(vec3(0.18, 0.175, 0.178), vec3(0.39, 0.375, 0.360), fine * 0.7 + med * 0.3);
            albedo = mix(albedo * (1.0 - pAo * 0.28), pebCol, pMask);
            N = normalize(N + vec3(s1.x + s2.x, 0.0, s1.y + s2.y) * (2.8 * wS));
            rough = mix(rough, 0.38, pMask);
            specBoost = mix(specBoost, 0.14, pMask);
        }

        if (rawIdx > 141.5 && rawIdx < 148.5 && wL > 0.30) {
            vec2 aBase = vec2(aCol, aRow);
            float rotQ = floor(tgHash(cell + vec2(rawIdx * 0.37, 5.1)) * 4.0);
            float dC = 0.042;
            float c0 = tgSlateCrack(aBase, localUv, rotQ, p);
            float cR = tgSlateCrack(aBase, localUv + vec2(dC, 0.0), rotQ, p + vec2(dC, 0.0));
            float cU = tgSlateCrack(aBase, localUv + vec2(0.0, dC), rotQ, p + vec2(0.0, dC));
            float cC = c0 * 0.64 + 0.18 * (cR + cU);
            float fiss = clamp(max(smoothstep(0.20, 0.76, cC) * 0.80, crack * 0.48), 0.0, 1.0) * wL;
            vec2 cBev = vec2(cR - c0, cU - c0) * (3.2 * wL);
            N = normalize(N + vec3(cBev.x, 0.0, cBev.y));
            float lip = smoothstep(0.06, 0.36, cC) * (1.0 - smoothstep(0.42, 0.84, cC)) *
                        max(dot(normalize(vec3(cBev.x, 0.32, cBev.y)), u_keyDir), 0.0);
            albedo = mix(albedo + vec3(0.115, 0.122, 0.145) * lip * wL, vec3(0.095, 0.105, 0.150), fiss * 0.62);
            rough = mix(rough, 0.90, fiss);
            specBoost = mix(specBoost, 0.025, fiss);
        }

        // Fire-wall scorch bed darkening + glowing ash seam beneath active fire walls
        if (scorchFlag > 0.5) {
            float dCtr = length(localUv - vec2(0.5));
            float scorch = smoothstep(0.62, 0.18, dCtr);
            albedo = mix(albedo, vec3(0.025, 0.018, 0.014), scorch * 0.82);
            rough = mix(rough, 0.92, scorch);
        }
    } else {
        albedo = tgToLinear(texSrgb);
        rough = 0.88;
        specBoost = 0.03;
    }

    float canopy = smoothstep(0.22, 0.78, tgNoise(p * 0.095 + vec2(u_time * 0.018, u_time * 0.011)));
    float dappleSun = mix(0.88, 1.10, canopy);
    vec3 dappleTint = mix(vec3(0.95, 0.98, 1.05), vec3(1.05, 1.01, 0.94), canopy);

    float NoL = max(dot(N, u_keyDir), 0.0);
    float NoF = max(dot(N, u_fillDir), 0.0);
    float keyNorm = max(u_keyDir.y, 0.28);
    float sunFactor = (NoL / keyNorm) * mix(1.0 - u_shadowStrength, 1.0, sh) * dappleSun;
    vec3 shadowCool = mix(vec3(0.72, 0.85, 1.22), vec3(1.0), sh);
    vec3 lit = albedo * (u_keyColor * dappleTint * sunFactor * 0.29 + u_skyColor * 0.20 * u_lightMix.x * shadowCool + u_fillColor * NoF * 0.14);

    if (u_pbrFloor != 0) {
        vec3 H = normalize(u_keyDir + V);
        float NoH = max(dot(N, H), 0.0);
        float NoV = max(dot(N, V), 0.05);
        float fres = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
        float ggx = tgDggx(NoH, max(rough * rough, 0.035));
        float sandSparkle = m0.g > 0.05 ? (m0.g * smoothstep(0.86, 0.97, tgNoise(p * 62.0)) * pow(NoH, 32.0) * 0.42 * aaSpark) : 0.0;
        lit += u_keyColor * (ggx * specBoost * 0.045 * NoL + sandSparkle) * sh;
        lit += u_skyColor * fres * specBoost * 0.12 * u_lightMix.x;
    }

    for (int i = 0; i < 8; ++i) {
        if (i >= u_glowCount) break;
        vec4 glw = u_glows[i];
        float d = length(p - glw.xy) / max(glw.z, 0.25);
        float flick = 0.86 + 0.14 * sin(u_time * 10.5 + float(i) * 2.3);
        vec3 gDir = normalize(vec3(glw.x - p.x, 0.9, glw.y - p.y));
        float gWrap = 0.65 + 0.35 * max(dot(N, gDir), 0.0);
        lit += (albedo + vec3(0.05)) * u_glowColors[i] * exp(-d * d * 2.1) * glw.w * flick * gWrap;
    }

    vec3 outCol = applyFlyoverHaze(tgToSrgb(tgAces(lit * 1.06 * u_lightMix.z)), v_worldPos);
    if (u_gridAlpha > 0.001) {
        vec2 gridD = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(1e-4));
        float line = 1.0 - clamp(min(gridD.x, gridD.y), 0.0, 1.0);
        vec2 majD = abs(fract(p / 5.0 - 0.5) - 0.5) / max(fwidth(p / 5.0), vec2(1e-4));
        float majLine = 1.0 - clamp(min(majD.x, majD.y), 0.0, 1.0);
        float alpha = clamp(line * u_gridAlpha + majLine * u_gridAlpha * 0.38, 0.0, 0.65);
        outCol = mix(outCol, u_gridColor, alpha);
    }

    fragColor = vec4(outCol * fogVis, 1.0);
}
)GLSL";

constexpr const char* kPondBankVs = R"GLSL(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec3 a_color;
uniform mat4 u_viewProj;
out vec3 v_worldPos;
out vec3 v_worldNormal;
out vec3 v_color;

void main() {
    v_worldPos = a_pos;
    v_worldNormal = a_normal;
    v_color = a_color;
    gl_Position = u_viewProj * vec4(a_pos, 1.0);
}
)GLSL";

constexpr const char* kPondBankFs = R"GLSL(
in vec3 v_worldPos;
in vec3 v_worldNormal;
in vec3 v_color;
uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform float u_time;
uniform vec3 u_cameraPos;
uniform vec4 u_flyoverFog;
uniform vec3 u_flyoverFogDist;
uniform vec3 u_keyDir;
uniform vec3 u_fillDir;
uniform vec3 u_keyColor;
uniform vec3 u_fillColor;
uniform vec3 u_skyColor;
uniform vec4 u_lightMix;
out vec4 fragColor;

vec3 pbAces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
vec3 pbToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(max(c, 0.0), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
float pbHash(vec2 c) {
    return fract(sin(dot(c, vec2(127.1, 311.7))) * 43758.5453);
}
float pbNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(pbHash(i), pbHash(i + vec2(1.0, 0.0)), u.x),
               mix(pbHash(i + vec2(0.0, 1.0)), pbHash(i + vec2(1.0, 1.0)), u.x), u.y);
}

void main() {
    vec2 xz = v_worldPos.xz;
    if (xz.x < 0.0 || xz.y < 0.0 || xz.x > u_mapSize.x || xz.y > u_mapSize.y) discard;
    float fogVis = 1.0;
    if (u_fogEnabled != 0) {
        fogVis = smoothstep(0.18, 0.72, texture(u_fogTex, clamp(xz / u_mapSize, vec2(0.001), vec2(0.999))).r);
        if (fogVis < 0.005) {
            fragColor = vec4(0.0, 0.0, 0.0, 1.0);
            return;
        }
    }
    vec3 N = normalize(v_worldNormal);
    float NoL = max(dot(N, u_keyDir), 0.0);
    float NoF = max(dot(N, u_fillDir), 0.0);
    float topRim = smoothstep(-0.38, -0.02, v_worldPos.y);
    float subDepth = smoothstep(-0.10, -0.78, v_worldPos.y);
    float siltVar = 0.86 + 0.28 * pbNoise(xz * 4.5 + vec2(v_worldPos.y * 2.1, 1.7));
    float c1 = pbNoise(xz * 1.45 + vec2(u_time * 0.18, -u_time * 0.12));
    float c2 = pbNoise(xz * 2.10 + vec2(-u_time * 0.14, u_time * 0.17));
    float caust = smoothstep(0.48, 0.86, c1 * 0.55 + c2 * 0.45) * subDepth;
    vec3 baseCol = v_color * siltVar + vec3(0.010, 0.048, 0.145) * caust * 0.42;
    vec3 lit = baseCol * (u_keyColor * (NoL * 0.40 + 0.14) + u_skyColor * (0.28 + 0.12 * topRim) * u_lightMix.x + u_fillColor * NoF * 0.22);
    vec3 outCol = pbToSrgb(pbAces(lit * 1.15 * u_lightMix.z));
    if (u_flyoverFog.a > 0.001) {
        float camDist = length(v_worldPos - u_cameraPos);
        float distHaze = smoothstep(u_flyoverFogDist.x, u_flyoverFogDist.y, camDist);
        float edgeD = min(min(xz.x, u_mapSize.x - xz.x), min(xz.y, u_mapSize.y - xz.y));
        float edgeHaze = smoothstep(u_flyoverFogDist.z, 0.15, edgeD);
        float haze = clamp(max(distHaze * 0.86, edgeHaze), 0.0, 1.0) * u_flyoverFog.a;
        outCol = mix(outCol, u_flyoverFog.rgb, haze);
    }
    fragColor = vec4(outCol * fogVis, 1.0);
}
)GLSL";

constexpr const char* kBasinSealVs = R"GLSL(
layout(location = 0) in vec2 a_unitPos;
uniform mat4 u_viewProj;
uniform vec2 u_mapSize;
out vec2 v_xz;
out float v_y;

void main() {
    float x = a_unitPos.x * u_mapSize.x;
    float y = mix(-1.35, 0.0, a_unitPos.y);
    float z = u_mapSize.y;
    v_xz = vec2(x, z - 0.05);
    v_y = y;
    gl_Position = u_viewProj * vec4(x, y, z, 1.0);
}
)GLSL";

constexpr const char* kBasinSealFs = R"GLSL(
in vec2 v_xz;
in float v_y;
uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
out vec4 fragColor;

void main() {
    float fogVis = 1.0;
    if (u_fogEnabled != 0) {
        fogVis = smoothstep(0.18, 0.72, texture(u_fogTex, clamp(v_xz / u_mapSize, vec2(0.001), vec2(0.999))).r);
    }
    float depthT = clamp(-v_y / 1.35, 0.0, 1.0);
    vec3 col = mix(vec3(0.025, 0.075, 0.145), vec3(0.008, 0.024, 0.068), depthT);
    fragColor = vec4(col * fogVis, 1.0);
}
)GLSL";

}  // namespace
