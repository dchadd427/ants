// Shared GLSL 330 Core / 300 ES shaders for chunked 32x32 PBR terrain, recessed pond bed with caustics,
// translucent animated water surface, south-edge pond basin seal, and GPU chunk mask stitch/blur builder.
// Included strictly by terrain_3d.cpp (never carries a #version line; gl_shader.cpp prepends the platform header).

#include <string>

namespace {

// Join long sources once at runtime. Adjacent literals count as one for -Woverlength-strings.
#include "shaders_3d_shadow_pcf.inc"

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
    vec4 tile = texture(u_mapTex, (cell + 0.5) / u_mapSize);
    float idx = floor(tile.r * 255.0 + 0.5);
    float o = 1.0 / 64.0;
    vec2 ac = vec2(mod(idx, u_atlasGrid.x), floor(idx / u_atlasGrid.x));
    vec4 s0 = texture(u_atlasMask, (ac + clamp(luv + vec2(-o, -o), lo, hi)) / u_atlasGrid);
    vec4 s1 = texture(u_atlasMask, (ac + clamp(luv + vec2( o, -o), lo, hi)) / u_atlasGrid);
    vec4 s2 = texture(u_atlasMask, (ac + clamp(luv + vec2(-o,  o), lo, hi)) / u_atlasGrid);
    vec4 s3 = texture(u_atlasMask, (ac + clamp(luv + vec2( o,  o), lo, hi)) / u_atlasGrid);
    // Keep a tile shoulder through painted diagonals. Water already uses
    // the exact tile footprint. Both go through the same rounding pass.
    vec3 paint = 0.25 * (s0 + s1 + s2 + s3).rgb;
    vec3 center = texture(u_atlasMask, (ac + 0.5) / u_atlasGrid).rgb;
    fragColor = vec4(mix(paint, center, 0.70), tile.a);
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
uniform vec2 u_worldMin;
uniform float u_span;

// Hash both displacement axes together. Integer lattice coordinates keep
// adjacent chunk halos consistent, including negative perimeter positions.
vec2 grain(ivec2 i) {
    uvec2 h = uvec2(i.x) * uvec2(374761393u, 668265263u)
            + uvec2(i.y) * uvec2(2246822519u, 3266489917u);
    h = (h ^ (h >> 13u)) * 1274126177u;
    return vec2(h >> 8u) / 16777216.0 - 0.5;
}
vec2 field(vec2 p) {
    ivec2 i = ivec2(floor(p));
    vec2 f = smoothstep(0.0, 1.0, fract(p));
    return mix(mix(grain(i), grain(i+ivec2(1,0)), f.x),
               mix(grain(i+ivec2(0,1)), grain(i+ivec2(1)), f.x), f.y);
}
vec2 edgeWarp(vec2 p) {
    vec2 broad = field(p * 0.83);
    vec2 q = mat2(0.8,0.6,-0.6,0.8) * p + 0.24 * broad;
    vec2 clumps = field(q * 2.37);
    return 0.165 * broad + 0.082 * clumps + 0.040 * field(q * 5.61 + 0.31 * clumps)
         + 0.020 * field(p * 11.41);
}

void main() {
    vec2 baseUv = v_uv * u_uvScale + u_uvBias;
    // Filter the original footprint, then move the rounded iso-contours
    // together. One tile of scratch margin covers both warp and kernel.
    if (u_final != 0) {
        vec2 p = u_worldMin + baseUv * u_span;
        baseUv += edgeWarp(p) / u_span;
    }
    vec4 sm = vec4(0.0);
    float sum = 0.0;
    // At 24 px/tile this rounds the corner without reaching past the
    // midpoint of the next edge. Keep the bank mesh kernel in sync.
    for (int k = -12; k <= 12; ++k) {
        float x = float(k) / 5.6;
        float weight = exp(-0.5 * x * x);
        sm += weight * texture(u_srcTex, clamp(baseUv + u_step * float(k), u_clampMin, u_clampMax));
        sum += weight;
    }
    sm /= sum;
    if (u_final != 0) {
        // Keep the water S-curve independent of land sharpening.
        float uW = clamp((sm.a - 0.22) / 0.56, 0.0, 1.0);
        uW = uW * uW * (3.0 - 2.0 * uW);
        // Round on a wide footprint but keep the costly mixed-material
        // band narrow. Include residual soil so three-way joins stay filled.
        vec4 land = vec4(sm.rgb, max(0.0, 1.0 - dot(sm, vec4(1.0))));
        land = smoothstep(0.18, 0.82, land);
        vec3 uLand = land.rgb / max(dot(land, vec4(1.0)), 0.001);
        float ls = uLand.x + uLand.y + uLand.z;
        float rem = max(0.0, 1.0 - uW);
        if (ls > rem && ls > 1e-4) uLand *= rem / ls;
        sm = vec4(uLand, uW);
    }
    fragColor = sm;
}
)GLSL";

const char* landBakeFs() {
    static const std::string source = std::string(R"GLSL(
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_mapTex;
uniform sampler2DArray u_maskArray;
uniform sampler2D u_noiseTex;
uniform sampler2DArray u_detailLut;
uniform vec2 u_mapSize;
uniform vec2 u_chunkOrigin;
uniform float u_chunkHalo;
uniform float u_chunkSpan;
uniform float u_chunkLayer;

float lbNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return texture(u_noiseTex, (i + u + 0.5) * (1.0 / 256.0)).r;
}

vec4 lbMask(vec2 wp) {
    vec2 uv = clamp((wp - u_chunkOrigin + vec2(u_chunkHalo)) / u_chunkSpan, vec2(0.002), vec2(0.998));
    return texture(u_maskArray, vec3(uv, u_chunkLayer));
}

float lbMaskHeight(vec4 m) {
    float wM = m.r, wS = m.g, wL = m.b, wW = m.a;
    float wG = max(0.0, 1.0 - wM - wS - wL - wW);
    return wG * 0.22 - wM * 0.14 + wS * 0.30 + wL * 0.43 - wW * 0.55;
}

vec4 lbGravelLayer(vec2 q, float density) {
    vec4 s = texture(u_detailLut, vec3(q * 0.095, 0.0));
    float densScale = clamp(density * 1.25, 0.25, 1.0);
    return vec4(s.r * densScale, s.g * densScale, s.a, s.b * densScale);
}

vec3 lbGravelColor(float id) {
    vec3 c0 = vec3(0.115, 0.110, 0.108);
    vec3 c1 = vec3(0.24, 0.255, 0.285);
    vec3 c2 = vec3(0.41, 0.295, 0.195);
    vec3 c3 = vec3(0.50, 0.45, 0.39);
    float t = clamp(id, 0.0, 1.0) * 3.0;
    if (t < 1.0) return mix(c0, c1, t);
    if (t < 2.0) return mix(c1, c2, t - 1.0);
    return mix(c2, c3, t - 2.0);
}

vec4 lbRiverPebble(vec2 luv, vec2 ctr, vec2 rad, float cs, float sn, vec2 wp) {
    vec2 dv = luv - ctr;
    vec2 rdv = vec2(dv.x * cs + dv.y * sn, -dv.x * sn + dv.y * cs);
    vec2 q = rdv / rad;
    float dist = length(q) + (lbNoise(wp * 9.5 + ctr * 11.0) - 0.5) * 0.11;
    float mask = smoothstep(1.04, 0.78, dist);
    float rimAo = smoothstep(0.84, 1.04, dist) * (1.0 - smoothstep(1.04, 1.42, dist));
    return vec4(0.0, 0.0, mask, rimAo);
}

void main() {
    vec2 wp = u_chunkOrigin - vec2(u_chunkHalo) + v_uv * u_chunkSpan;
    vec2 p = clamp(wp, vec2(0.0), u_mapSize - vec2(1e-4));
    vec4 m0 = lbMask(p);
    float waterW = m0.a;
    float wM0 = m0.r, wS0 = m0.g, wL0 = m0.b;
    float wG0 = max(0.0, 1.0 - wM0 - wS0 - wL0 - waterW);
    float wSum0 = max(wG0 + wM0 + wS0 + wL0, 1e-4);
    wG0 /= wSum0; wM0 /= wSum0; wS0 /= wSum0; wL0 /= wSum0;
    float maxRaw = max(max(wG0, wM0), max(wS0, wL0));

    float broad = lbNoise(p * 0.14 + vec2(5.3, 2.7));
    float patchTone = lbNoise(p * 0.31 + vec2(13.1, 8.4));
    float macro = lbNoise(p * 0.44) * 0.68 + lbNoise(p * 0.96 + vec2(7.1, 3.9)) * 0.32;
    float med = lbNoise(p * 2.65 + vec2(2.3, 9.7));
    float fine = lbNoise(p * 14.5);

    vec4 slateLut = vec4(0.0, 0.5, 0.5, 0.0);
    float crack = 0.0;
    if (wG0 > 0.005 || wL0 > 0.001) {
        slateLut = texture(u_detailLut, vec3(p * 0.13, 1.0));
        crack = slateLut.a;
    }
    vec4 gCoarse = vec4(0.0);
    float stoneMask = 0.0;
    if (wG0 > 0.005 || wS0 > 0.005) {
        float gZone = smoothstep(0.24, 0.78, broad * 0.55 + patchTone * 0.45);
        gCoarse = lbGravelLayer(p * 5.2, mix(0.28, 0.76, gZone));
        stoneMask = clamp(gCoarse.x * 0.88, 0.0, 1.0);
    }

    float wG = wG0, wM = wM0, wS = wS0, wL = wL0;
    if (maxRaw < 0.994) {
        float edgeGrain = lbNoise(p * 7.2 + vec2(3.7, 9.1));
        float pebLift = gCoarse.x * gCoarse.y;
)GLSL" R"GLSL(
        float hG = (med - 0.5) * 0.16 + (edgeGrain - 0.5) * 0.12 + (fine - 0.5) * 0.06;
        float hM = (0.5 - med) * 0.14 + (edgeGrain - 0.5) * 0.09 - pebLift * 0.14;
        float hS = (med - 0.5) * 0.16 + (edgeGrain - 0.5) * 0.13 + (fine - 0.5) * 0.07 + pebLift * 0.24;
        float hL = (edgeGrain - 0.5) * 0.08 + (fine - 0.5) * 0.05;
        float sG = wG0 > 0.001 ? wG0 + 4.0 * wG0 * (1.0 - wG0) * hG : 0.0;
)GLSL")
        + R"GLSL(        float sM = wM0 > 0.001 ? wM0 + 4.0 * wM0 * (1.0 - wM0) * hM : 0.0;
        float sS = wS0 > 0.001 ? wS0 + 4.0 * wS0 * (1.0 - wS0) * hS : 0.0;
        float sL = wL0 > 0.001 ? wL0 + 4.0 * wL0 * (1.0 - wL0) * hL : 0.0;
        float topS = max(max(sG, sM), max(sS, sL));
        float band = 0.085;
        float kG = max(sG - (topS - band), 0.0);
        float kM = max(sM - (topS - band), 0.0);
        float kS = max(sS - (topS - band), 0.0);
        float kL = max(sL - (topS - band), 0.0);
        kG *= kG; kM *= kM; kS *= kS; kL *= kL;
        float kSum = max(kG + kM + kS + kL, 1e-5);
        wG = kG / kSum; wM = kM / kSum; wS = kS / kSum; wL = kL / kSum;
    }

    vec3 colDirt = vec3(0.0), colMud = vec3(0.0), colSand = vec3(0.0), colSlate = vec3(0.0);
    float mudWet = 0.0, slateFiss = 0.0;
    if (wG > 0.005) {
        float mottle = macro * 0.55 + med * 0.45;
        float mulch = smoothstep(0.76, 0.91, fine);
        float edgeDist = min(min(p.x, u_mapSize.x - p.x), min(p.y, u_mapSize.y - p.y));
        float edgeMoss = smoothstep(3.8, 0.0, edgeDist) * smoothstep(0.42, 0.78, macro * 0.6 + med * 0.4);
        colDirt = mix(vec3(0.185, 0.130, 0.095), vec3(0.342, 0.248, 0.182), clamp(macro * 0.52 + med * 0.28 + broad * 0.20, 0.0, 1.0));
        colDirt = mix(colDirt, vec3(0.260, 0.240, 0.222), smoothstep(0.38, 0.78, patchTone) * 0.44);
        colDirt = mix(colDirt, vec3(0.405, 0.316, 0.236), smoothstep(0.56, 0.88, broad * 0.65 + mottle * 0.35) * 0.36);
        colDirt *= (0.91 + 0.16 * mottle);
        vec3 cCol = lbGravelColor(gCoarse.z) * (0.86 + 0.24 * gCoarse.y);
        colDirt *= (1.0 - gCoarse.w * 0.10);
        colDirt = mix(colDirt, cCol, gCoarse.x * 0.28);
        colDirt = mix(colDirt, vec3(0.135, 0.095, 0.070), mulch * 0.13 + crack * 0.13);
        colDirt = mix(colDirt, vec3(0.105, 0.195, 0.055), edgeMoss * 0.28) * (0.95 + 0.10 * fine);
    }
    if (wM > 0.005) {
        vec2 mR1 = mat2(0.84, 0.54, -0.54, 0.84) * p, mR2 = mat2(0.56, -0.83, 0.83, 0.56) * p;
        float mudVar = (lbNoise(mR1 * 0.62 + vec2(2.3, 5.1)) - 0.5) * 0.18 +
                       (lbNoise(mR2 * 1.38 + vec2(7.1, 3.4)) - 0.5) * 0.08;
        float r1 = 0.86;
        vec4 ma = lbMask(p + vec2(r1, r1)), mb = lbMask(p + vec2(-r1, r1));
        vec4 mc = lbMask(p + vec2(r1, -r1)), md = lbMask(p + vec2(-r1, -r1));
        float avgM = 0.25 * (ma.r + mb.r + mc.r + md.r);
        float avgW = 0.25 * (ma.a + mb.a + mc.a + md.a);
        float mudDensity = wM0 * 0.30 + avgM * 0.70;
        float noWat = 1.0 - smoothstep(0.08, 0.56, max(waterW, avgW)) * 0.65;
        float deepCore = smoothstep(0.14, 0.98, mudDensity + mudVar) * noWat;
        float mudFlow0 = lbNoise(mR1 * vec2(1.45, 1.95) + vec2(broad * 0.55, macro * 0.45 + 2.4));
        float flowB = lbNoise(mR2 * vec2(1.85, 2.35) + vec2(-mudFlow0 * 0.75, broad * 0.42 + 5.1));
        float ooze = mudFlow0 * 0.54 + flowB * 0.46;
        float siltFine = fine * 0.48 + lbNoise(mR2 * 19.0 + vec2(mudFlow0 * 0.4, 3.1)) * 0.52;
)GLSL" R"GLSL(
        float wetCurve = pow(deepCore, 1.15);
        mudWet = clamp(mix(0.16, 0.84, wetCurve) * (0.78 + 0.22 * ooze), 0.0, 1.0);
        vec3 bankCol = mix(vec3(0.080, 0.075, 0.069), vec3(0.102, 0.095, 0.086), clamp(broad * 0.26 + ooze * 0.74, 0.0, 1.0)) * (0.93 + 0.14 * siltFine);
        vec3 midMudCol = mix(vec3(0.055, 0.053, 0.051), vec3(0.070, 0.067, 0.064), clamp(ooze * 0.72 + broad * 0.28, 0.0, 1.0)) * (0.94 + 0.12 * siltFine);
        vec3 poolCol = mix(vec3(0.034, 0.034, 0.035), vec3(0.046, 0.046, 0.047), clamp(ooze * 0.70 + broad * 0.30, 0.0, 1.0)) * (0.95 + 0.10 * siltFine);
        colMud = mix(mix(bankCol, midMudCol, smoothstep(0.04, 0.68, deepCore)), poolCol, pow(smoothstep(0.28, 1.00, deepCore), 1.25));
    }
    if (wS > 0.005) {
)GLSL"
        + R"GLSL(        float dune = 0.5 + 0.5 * sin(p.x * 4.6 + p.y * 2.9 + macro * 4.2 + broad * 2.8);
        float sMulch = smoothstep(0.76, 0.91, fine);
        vec3 sandWarm = mix(vec3(0.52, 0.46, 0.39), vec3(0.73, 0.66, 0.57), dune * 0.34 + macro * 0.42 + broad * 0.24);
        colSand = mix(sandWarm, vec3(0.56, 0.53, 0.49), smoothstep(0.42, 0.80, patchTone) * 0.35) * (0.94 + 0.12 * fine);
        colSand *= (1.0 - gCoarse.w * 0.08);
        colSand = mix(colSand, mix(lbGravelColor(gCoarse.z), vec3(0.68, 0.64, 0.58), 0.38), gCoarse.x * 0.20);
        colSand = mix(colSand, vec3(0.41, 0.36, 0.30), sMulch * 0.15);
    }
    if (wL > 0.005) {
        colSlate = mix(vec3(0.19, 0.20, 0.29), vec3(0.34, 0.35, 0.45), med * 0.65 + fine * 0.35);
        slateFiss = slateLut.x;
        colSlate *= (0.91 + 0.16 * slateLut.y) * (0.95 + 0.10 * slateLut.z);
        colSlate = mix(colSlate, colSlate * vec3(0.56, 0.58, 0.64), slateFiss * 0.68);
        colSlate = mix(colSlate, vec3(0.11, 0.12, 0.17), crack * 0.22);
        colSlate = mix(colSlate, vec3(0.12, 0.20, 0.09), max(slateFiss * 0.50, crack) * smoothstep(0.50, 0.84, macro) * 0.26);
    }

    vec3 albedo = colDirt * wG + colMud * wM + colSand * wS + colSlate * wL;
    float rough = wG * mix(0.89, 0.66, stoneMask * 0.60) + wM * mix(0.74, 0.34, mudWet) +
                  wS * mix(0.83, 0.68, stoneMask * 0.45) + wL * mix(0.58, 0.88, slateFiss * 0.75);

    float wetNoise = (macro * 0.60 + med * 0.40 - 0.5) * 0.07;
    float wetBank = smoothstep(0.005, 0.32, waterW + wetNoise);
    float wetGloss = smoothstep(0.07, 0.40, waterW + wetNoise * 0.5);
    albedo *= mix(1.0, 0.72, wetBank);
    rough = mix(rough, min(rough, 0.30), wetGloss);

    float gradX = 0.0, gradZ = 0.0;
    if (maxRaw < 0.992 || waterW > 0.005) {
        float eps = 0.055;
        float hC = lbMaskHeight(m0);
        gradX = (hC - lbMaskHeight(lbMask(p + vec2(eps, 0.0)))) * 1.65;
        gradZ = (hC - lbMaskHeight(lbMask(p + vec2(0.0, eps)))) * 1.65;
    }
    vec3 N = normalize(vec3(gradX, 1.0, gradZ));
    float slope = clamp(length(N.xz), 0.0, 1.0);
    float ledgeFace = smoothstep(0.08, 0.45, wL0) * (1.0 - smoothstep(0.56, 0.92, wL0));
    float ledgeBaseAo = smoothstep(0.01, 0.16, wL0) * (1.0 - smoothstep(0.22, 0.50, wL0));
    float mudEdge = smoothstep(0.02, 0.30, wM0) * (1.0 - smoothstep(0.42, 0.82, wM0)) * (1.0 - smoothstep(0.16, 0.48, waterW));
    float mudDamp = smoothstep(0.05, 0.52, wM0) * (1.0 - wM) * (1.0 - wL) * (1.0 - smoothstep(0.16, 0.48, waterW));
    albedo = mix(albedo * (1.0 - slope * 0.15 - ledgeBaseAo * 0.24 - mudEdge * 0.05 - mudDamp * 0.16), vec3(0.068, 0.064, 0.060), mudEdge * 0.08);
)GLSL" R"GLSL(
    rough = mix(rough, min(rough, 0.58), max(mudEdge * 0.20, mudDamp * 0.45));
    albedo = mix(albedo, vec3(0.145, 0.152, 0.215), ledgeFace * 0.38);

    vec2 cell = floor(p);
    vec2 localUv = fract(p);
    float rawIdx = floor(texture(u_mapTex, (cell + 0.5) / u_mapSize).r * 255.0 + 0.5);
    if (rawIdx > 57.5 && rawIdx < 59.5 && wS > 0.30) {
        vec4 s1 = rawIdx < 58.5
            ? lbRiverPebble(localUv, vec2(0.80, 0.77), vec2(0.125, 0.100), -0.11, 0.99, p)
            : lbRiverPebble(localUv, vec2(0.69, 0.30), vec2(0.175, 0.112), -0.57, 0.82, p);
        vec4 s2 = rawIdx < 58.5
            ? lbRiverPebble(localUv, vec2(0.66, 0.58), vec2(0.068, 0.044), 0.32, 0.95, p)
            : lbRiverPebble(localUv, vec2(0.26, 0.82), vec2(0.145, 0.082), -0.99, 0.06, p);
        float pMask = clamp(max(s1.z, s2.z) * wS, 0.0, 1.0);
        float pAo = clamp(max(s1.w, s2.w) * (1.0 - pMask) * wS, 0.0, 1.0);
        vec3 pebCol = mix(vec3(0.18, 0.175, 0.178), vec3(0.39, 0.375, 0.360), fine * 0.7 + med * 0.3);
        albedo = mix(albedo * (1.0 - pAo * 0.28), pebCol, pMask);
        rough = mix(rough, 0.38, pMask);
    }

)GLSL"
        + R"GLSL(    vec3 encAlbedo = sqrt(clamp(albedo, vec3(0.0), vec3(1.0)));
    float encRough = (waterW > 0.50) ? 0.0 : (0.25 + 0.75 * clamp(rough, 0.0, 1.0));
    fragColor = vec4(encAlbedo, encRough);
}
)GLSL";
    return source.c_str();
}

#if !defined(__EMSCRIPTEN__)
constexpr const char* kHyperHeightFs = R"GLSL(
uniform sampler2DArray u_maskArray;
uniform vec2 u_origin, u_step;
uniform float u_layer;
out vec4 fragColor;

vec4 maskAt(vec2 p) {
    return textureLod(u_maskArray, vec3((p + 2.0) / 36.0, u_layer), 0.0);
}

void main() {
    vec2 local = (gl_FragCoord.xy - 1.5) * u_step;
    vec2 xz = u_origin + local;
    float w1 = sin(xz.x * 0.43 + xz.y * 0.27 + 0.8) * cos(xz.x * 0.29 - xz.y * 0.41 + 1.4);
    float w2 = sin(xz.x * 0.91 - xz.y * 0.67 + 2.3) * cos(xz.x * 0.58 + xz.y * 0.84 - 0.6);
    float w3 = sin(xz.x * 1.73 + xz.y * 1.41 + 0.4) * cos(xz.x * 1.37 - xz.y * 1.62 + 1.9);
    float w4 = sin(xz.x * 3.15 - xz.y * 2.45 + 1.1) * 0.5 + cos(xz.x * 2.65 + xz.y * 3.30 - 0.7) * 0.5;
    vec2 microWarp = vec2(0.032 * w2 + 0.016 * w4, 0.030 * w1 - 0.016 * w3);
    vec2 q = local + microWarp;
    vec4 m = maskAt(local);
    vec4 tight = vec4(0.0);
    float wDeep = 0.0;
    for (int j = 0; j < 16; ++j) {
        float a = float(j) * 2.399963;
        vec2 dir = vec2(cos(a), sin(a)) * sqrt(float(j) + 0.5);
        tight += maskAt(q + dir * (0.26 / 4.0)) / 16.0;
    }
    // Opposite pairs keep the depth estimate symmetric at straight banks.
    for (int j = 0; j < 6; ++j) {
        float a = float(j) * 0.52359878;
        vec2 offset = vec2(cos(a), sin(a)) * 0.55;
        wDeep += (maskAt(local + offset).a + maskAt(local - offset).a) / 12.0;
    }
    // Smooth 16-tap Vogel-disk average across the last walkable tile (~1.08-tile radius) so the
    // shoreline beach curves smoothly down across walkable mud with zero ring steps or cliffs (#352).
    float beachAvg = 0.0;
    for (int j = 0; j < 16; ++j) {
        float a = float(j) * 2.399963;
        vec2 dir = vec2(cos(a), sin(a)) * (sqrt(float(j) + 0.5) * (1.08 / 4.0));
        beachAvg += maskAt(q + dir).a;
    }
    beachAvg /= 16.0;
    float beachSlope = smoothstep(0.02, 0.54, beachAvg);
)GLSL" R"GLSL(
    // Softly rounded shoreline coverage keeps the waterline locked to the water-tile edge while
    // eliminating boxy 90-degree cliff corners.
    vec2 d = vec2(0.14);
    vec4 sides = vec4(maskAt(local+d).a, maskAt(local-d).a,
                      maskAt(local+vec2(d.x,-d.y)).a, maskAt(local+vec2(-d.x,d.y)).a);
    float coverage = dot(smoothstep(vec4(0.18), vec4(0.82), sides), vec4(0.25));
    float wShore = clamp(mix(m.a, coverage, 0.75), 0.0, 1.0);
    float mudDip = smoothstep(0.18, 0.84, mix(tight.r, m.r, 0.52));
    float relief = 0.022*w1 + 0.014*w2 + 0.009*w3 + 0.005*w4;
    float earth = max(-0.052, 0.011 + relief * (1.0 - 0.78*mudDip) - 0.044*mudDip);
    earth += 0.026 * smoothstep(0.24, 0.76, m.b);
    // Blend the broad footprint into the precise tile contour only at the waterline.
    // Keep even a single-tile channel deep enough to read as water.
    float bank = mix(earth, -0.124 + relief*0.12, beachSlope);
    bank = mix(bank, -0.145, smoothstep(0.02,0.50,wShore));
    float shelf = smoothstep(0.50,0.99,wShore);
    float basin = smoothstep(0.52,1.0,0.68*beachAvg+0.32*wDeep);
    float bedH = -0.190 - 0.250*basin + relief*0.24;
    float height = mix(bank, bedH, shelf);
    // Wide damp-bank field (b channel): nearest water within ~2.2 tiles, falling off with distance. The shaped mask
    // is zero beyond ~0.3 tiles from the waterline, so probe rings of 8 directions instead.
    float wetWide = m.a;
    for (int j = 0; j < 8; ++j) {
        float a = float(j) * 0.78539816;
        vec2 dir = vec2(cos(a), sin(a));
        wetWide = max(wetWide, 0.88 * maskAt(local + dir * 0.8).a);
        wetWide = max(wetWide, 0.62 * maskAt(local + dir * 1.4).a);
        wetWide = max(wetWide, 0.34 * maskAt(local + dir * 1.85).a);
    }
    fragColor = vec4(height, wShore, wetWide, 1.0);
}
)GLSL";
#endif

constexpr const char* kTileGroundVs = R"GLSL(
layout(location = 0) in vec2 a_unitPos;
layout(location = 1) in vec4 a_chunkRect;
layout(location = 2) in float a_chunkLayer;
layout(location = 3) in vec2 a_maskOrigin;
uniform mat4 u_viewProj;
uniform float u_yOffset;
uniform float u_chunkHalo;
uniform float u_chunkSpan;
uniform int u_hyperrealism;
uniform sampler2D u_elevTex;
uniform vec2 u_mapSizeVs;
uniform int u_hasSimElev;
out vec3 v_worldPos;
out vec3 v_geoNormal;
flat out vec2 v_chunkOrigin;
flat out float v_chunkLayer;

float simElevAt(vec2 xz) {
    vec2 sz = max(u_mapSizeVs, vec2(1.0));
    vec2 uv = clamp(xz / sz, vec2(0.5) / sz, vec2(1.0) - vec2(0.5) / sz);
    vec2 e = texture(u_elevTex, uv).rg;
    return (e.x * 65280.0 + e.y * 255.0) * (4.5 / 65535.0);
}

#if !defined(ANTS_WEBGL)
uniform sampler2DArray u_heightArray;
out vec3 v_ground;
vec3 hyperGroundHeight(ivec2 ij) {
    return texelFetch(u_heightArray, ivec3(clamp(ij, ivec2(0), ivec2(130)), int(a_chunkLayer)), 0).rgb;
}
// Water instances cover tight sub-rectangles of a chunk, so index by world offset from the chunk origin
// using the actual chunk span (<= 32 tiles on right/bottom map edges) to prevent chunk-boundary seams.
vec2 hyperChunkSpan() {
    return min(vec2(32.0), max(vec2(1.0), u_mapSizeVs - a_maskOrigin));
}
vec3 hyperGroundAt(vec2 xz) {
    vec2 t = (xz - a_maskOrigin) * (128.0 / hyperChunkSpan()) + 1.0;
    ivec2 i0 = ivec2(floor(t));
    vec2 f = fract(t);
    return mix(mix(hyperGroundHeight(i0), hyperGroundHeight(i0 + ivec2(1, 0)), f.x),
               mix(hyperGroundHeight(i0 + ivec2(0, 1)), hyperGroundHeight(i0 + ivec2(1, 1)), f.x), f.y);
}
#endif

void main() {
    vec2 xz = a_chunkRect.xy + a_unitPos * a_chunkRect.zw;
    float y = u_yOffset;
    vec3 gN = vec3(0.0, 1.0, 0.0);
#if !defined(ANTS_WEBGL)
    v_ground = vec3(0.0);
    if (u_hyperrealism != 0) {
        vec2 invStep = 128.0 / hyperChunkSpan();
        ivec2 ij = ivec2(floor((xz - a_maskOrigin) * invStep + 0.5)) + 1;
        v_ground = hyperGroundAt(xz);
        if (abs(u_yOffset) < 0.001) {
            y = v_ground.x;
            float dx = (hyperGroundHeight(ij - ivec2(1,0)).x - hyperGroundHeight(ij + ivec2(1,0)).x) * (0.5 * invStep.x);
            float dz = (hyperGroundHeight(ij - ivec2(0,1)).x - hyperGroundHeight(ij + ivec2(0,1)).x) * (0.5 * invStep.y);
            gN = normalize(vec3(dx, 1.0, dz));
        }
    }
#endif
    if (u_hasSimElev == 1 && abs(u_yOffset) < 0.001) {
        y += simElevAt(xz);
        const float se = 0.35;
        float sdx = (simElevAt(xz - vec2(se, 0.0)) - simElevAt(xz + vec2(se, 0.0))) / (2.0 * se);
        float sdz = (simElevAt(xz - vec2(0.0, se)) - simElevAt(xz + vec2(0.0, se))) / (2.0 * se);
        gN = normalize(vec3(gN.x / max(gN.y, 0.25) + sdx, 1.0, gN.z / max(gN.y, 0.25) + sdz));
    }
    if (u_hasSimElev >= 2) { y = 3.912; gN = vec3(0,1,0); }
    vec3 wp = vec3(xz.x, y, xz.y);
    v_worldPos = wp;
    v_geoNormal = gN;
    v_chunkOrigin = a_maskOrigin;
    v_chunkLayer = a_chunkLayer;
    gl_Position = u_viewProj * vec4(wp, 1.0);
}
)GLSL";

const char* tileGroundFs() {
    static const std::string source = std::string(R"GLSL(
in vec3 v_worldPos;
in vec3 v_geoNormal;
#if !defined(ANTS_WEBGL)
in vec3 v_ground;
uniform float u_waterY;
#endif
flat in vec2 v_chunkOrigin;
flat in float v_chunkLayer;
uniform sampler2D u_atlasTex;
uniform sampler2D u_mapTex;
uniform sampler2DArray u_maskArray;
uniform sampler2DShadow u_shadowMap;
uniform sampler2D u_fogTex;
uniform sampler2D u_noiseTex;
uniform int u_hasSimElev;
uniform sampler2D u_elevTex;
#if defined(ANTS_WEBGL) || defined(TERRAIN_HYPER_PHOTO_FAST)
uniform sampler2DArray u_detailLut;
#endif
#if defined(ANTS_WEBGL)
uniform sampler2DArray u_bakedLandArray;
uniform sampler2DShadow u_shadowDynMap;
uniform float u_shadowDynTexel;
uniform int u_useShadowDynMap;
#else
uniform sampler2D u_hdriTex;
uniform sampler2DArray u_photoAlbedoArr;
uniform sampler2DArray u_photoNormalArr;
uniform sampler2DArray u_photoRhArr;
uniform int u_hasHdri;
uniform int u_hasPhotoTex;
#endif
uniform mat4 u_lightViewProj;
uniform vec2 u_mapSize;
uniform vec2 u_atlasGrid;
uniform float u_chunkHalo;
uniform float u_chunkSpan;
uniform float u_gridAlpha;
uniform float u_shadowStrength;
uniform float u_shadowSoftness;
uniform float u_time;
uniform float u_shadowTexel;
uniform int u_pbrFloor;
uniform int u_useShadowMap;
uniform int u_quality;
uniform int u_hyperrealism;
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
uniform vec4 u_stormParams;
uniform vec4 u_snowParams;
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
    return mix(12.92 * c, 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}
vec3 tgAces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}
)GLSL") +
#include "shaders_3d_soil.inc"
        + R"GLSL(
float tgHash(vec2 c) {
    vec2 q = fract(c * vec2(0.1031, 0.1030));
    q += dot(q, q.yx + 33.33);
    return fract((q.x + q.y) * q.x);
}

vec2 tgHash2(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

// Fast smooth C1 value noise: single-tap hardware bilinear LUT on WebGL2 & macOS OpenGL, procedural hash elsewhere.
float tgNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
#if defined(ANTS_WEBGL) || defined(ANTS_MACOS_GL)
    return texture(u_noiseTex, (i + u + 0.5) * (1.0 / 256.0)).r;
#elif defined(TERRAIN_HYPER_PHOTO_FAST)
    return soilNoise(p);
#else
    return mix(mix(tgHash(i), tgHash(i + vec2(1.0, 0.0)), u.x),
               mix(tgHash(i + vec2(0.0, 1.0)), tgHash(i + vec2(1.0, 1.0)), u.x), u.y);
#endif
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



)GLSL" R"GLSL(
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

)GLSL"
        + R"GLSL(#if defined(TERRAIN_PASS_LAND) || defined(TERRAIN_PASS_WATER)
// Bounded single-cell concentric double-ring raindrop ripples (zero neighbor loops, WebGL2 ES 3.00 safe).
vec3 tgRainRippleLayer(vec2 q, mat2 rotM, float t, float speed) {
    vec2 ip = floor(q);
    vec2 fp = fract(q);
    vec2 h = tgHash2(ip);
    float cyc = fract(t * speed + h.x * 7.31 + h.y * 13.17);
    if (cyc >= 0.78) return vec3(0.0);
    float u = cyc / 0.78;
    vec2 dv = fp - (vec2(0.24) + h * 0.52);
    float d = length(dv);
    if (d > 0.24) return vec3(0.0);
    float r1 = mix(0.015, 0.21, pow(max(u, 1e-4), 0.72));
    float f1 = smoothstep(0.0, 0.08, u) * (1.0 - smoothstep(0.28, 1.0, u));
    float dr1 = (d - r1) / 0.017;
    float e1 = exp(-dr1 * dr1) * f1;
    float u2 = clamp((u - 0.14) / 0.86, 0.0, 1.0);
    float r2 = mix(0.010, 0.145, pow(max(u2, 1e-4), 0.74));
    float f2 = smoothstep(0.0, 0.10, u2) * (1.0 - smoothstep(0.25, 1.0, u2)) * 0.68;
    float dr2 = (d - r2) / 0.015;
    float e2 = exp(-dr2 * dr2) * f2;
    vec2 dir = (dv / max(d, 1e-4)) * rotM;
    float sl = (-dr1 * e1 - dr2 * e2) * 0.52;
    return vec3(dir * sl, clamp(e1 + e2, 0.0, 1.0));
}
vec3 tgRainRipples(vec2 p, float t, float strength) {
    if (strength <= 0.001) return vec3(0.0);
    mat2 r1 = mat2(0.866, 0.500, -0.500, 0.866);
    vec3 acc = tgRainRippleLayer((r1 * p) * 1.12, r1, t, 1.08);
    if (u_quality >= 1) {
        mat2 r2 = mat2(-0.574, 0.819, -0.819, -0.574);
        vec3 b = tgRainRippleLayer((r2 * p) * 1.62 + vec2(9.3, 4.7), r2, t, 1.34);
        acc = vec3(acc.xy + b.xy, max(acc.z, b.z));
    }
    if (u_quality >= 2) {
        mat2 r3 = mat2(0.342, -0.940, 0.940, 0.342);
        vec3 c = tgRainRippleLayer((r3 * p) * 2.22 + vec2(3.1, 14.2), r3, t, 1.58);
        acc = vec3(acc.xy + c.xy * 0.75, max(acc.z, c.z * 0.85));
    }
    return acc * strength;
}
#endif

#if defined(TERRAIN_PASS_BED) || defined(TERRAIN_PASS_WATER)
// Exact analytical C1 value noise + gradient: returns vec3(val, dval/dx, dval/dy) in ONE pass.
vec3 tgNoiseD(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    vec2 du = 6.0 * f * (1.0 - f);
    float a = tgHash(i);
    float b = tgHash(i + vec2(1.0, 0.0));
    float c = tgHash(i + vec2(0.0, 1.0));
    float d = tgHash(i + vec2(1.0, 1.0));
    float k1 = b - a;
    float k2 = c - a;
    float k3 = a - b - c + d;
    return vec3(a + k1 * u.x + k2 * u.y + k3 * u.x * u.y,
                du.x * (k1 + k3 * u.y),
                du.y * (k2 + k3 * u.x));
}

// Organic anisotropic wind-driven liquid ripple field scaled by u_quality (1 / 2 / 3-4 octaves).
// Returns vec3(dH/dx, dH/dz, normalizedHeight [0..1]).
vec3 tgWaterWaves(vec2 p, float t, float fineAa) {
#if defined(ANTS_WEBGL)
    // Prebaked periodic wave height + analytical gradient LUT (dual-scrolled rotated taps -> zero tiling).
    mat2 r1 = mat2(0.866, 0.500, -0.500, 0.866);
    vec2 s1 = vec2(0.125, 0.235);
    vec4 w1 = texture(u_detailLut, vec3((r1 * p) * s1 + vec2(t * 0.032, -t * 0.058), 2.0));
)GLSL"
        + R"GLSL(
    vec2 g1 = ((w1.gb * 2.0 - 1.0) * s1 * 7.2) * r1;
    if (u_quality <= 0) {
        return vec3(g1.x * 0.185, g1.y * 0.185, clamp(w1.r, 0.0, 1.0));
    }
    mat2 r2 = mat2(0.454, 0.891, -0.891, 0.454);
    vec2 s2 = vec2(0.215, 0.385);
    vec4 w2 = texture(u_detailLut, vec3((r2 * p) * s2 + vec2(-t * 0.048, t * 0.072) + vec2(0.37, 0.61), 2.0));
    vec2 g2 = ((w2.gb * 2.0 - 1.0) * s2 * 7.2) * r2;
    if (u_quality == 1) {
        vec2 grad2 = g1 * 0.155 + g2 * 0.105;
        return vec3(grad2.x, grad2.y, clamp(w1.r * 0.56 + w2.r * 0.44, 0.0, 1.0));
    }
    vec2 grad = g1 * 0.150 + g2 * 0.095;
    float hSum = w1.r * 0.52 + w2.r * 0.36;
    if (fineAa > 0.02) {
        mat2 r3 = mat2(-0.788, 0.616, -0.616, -0.788);
        vec2 s3 = vec2(0.42, 0.72);
)GLSL"
        + R"GLSL(        vec4 w3 = texture(u_detailLut, vec3((r3 * p) * s3 + vec2(t * 0.068, t * 0.092) + vec2(0.19, 0.73), 2.0));
        vec2 g3 = ((w3.gb * 2.0 - 1.0) * s3 * 6.0) * r3;
        grad += g3 * (0.036 * fineAa);
        hSum += w3.r * (0.12 * fineAa);
    }
    return vec3(grad.x, grad.y, clamp(hSum, 0.0, 1.0));
#else
    // Octave 1: broad isotropic organic wavelets drifting ESE (equal x/y frequency, no stretched bands)
    mat2 r1 = mat2(0.866, 0.500, -0.500, 0.866);
    vec2 s1 = vec2(1.25);
    vec3 n1 = tgNoiseD((r1 * p) * s1 + vec2(t * 0.22, -t * 0.42));
    vec2 g1 = (n1.yz * s1) * r1;
    if (u_quality <= 0) {
        return vec3(g1.x * 0.185, g1.y * 0.185, clamp(n1.x, 0.0, 1.0));
    }

    // Octave 2: intersecting cross-breeze ripples (rotated 38 deg — non-orthogonal so zero waffle grid!)
    mat2 r2 = mat2(0.454, 0.891, -0.891, 0.454);
    vec2 s2 = vec2(2.15);
    vec3 n2 = tgNoiseD((r2 * p) * s2 + vec2(-t * 0.34, t * 0.52) + vec2(11.3, 4.7) + n1.yz * 0.32);
    vec2 g2 = (n2.yz * s2) * r2;
    if (u_quality == 1) {
        vec2 grad2 = g1 * 0.155 + g2 * 0.105;
        return vec3(grad2.x, grad2.y, clamp(n1.x * 0.56 + n2.x * 0.44, 0.0, 1.0));
    }

    vec2 grad = g1 * 0.145 + g2 * 0.088;
    float hSum = n1.x * 0.42 + n2.x * 0.32;

    // Octave 3: crisp organic capillary wavelets catching liquid sky & sun glints
    mat2 r3 = mat2(-0.788, 0.616, -0.616, -0.788);
    vec2 s3 = vec2(3.90);
    vec3 n3 = tgNoiseD((r3 * p) * s3 + vec2(t * 0.48, t * 0.68) + vec2(5.1, 17.9) - n2.yz * 0.22);
    vec2 g3 = (n3.yz * s3) * r3;
    grad += g3 * 0.044;
    hSum += n3.x * 0.18;

    // Octave 4: fine sparkling micro-ripples (smoothly AA-faded at far zoom)
    if (fineAa > 0.02) {
        mat2 r4 = mat2(0.951, -0.309, 0.309, 0.951);
        vec2 s4 = vec2(6.90);
        vec3 n4 = tgNoiseD((r4 * p) * s4 + vec2(-t * 0.65, -t * 0.88) + vec2(21.7, 9.4));
        vec2 g4 = (n4.yz * s4) * r4;
        grad += g4 * (0.019 * fineAa);
        hSum += n4.x * (0.08 * fineAa);
    }
    return vec3(grad.x, grad.y, clamp(hSum, 0.0, 1.0));
#endif
}
#endif

#if defined(TERRAIN_PASS_BED)
// Animated Voronoi cellular light-web caustics: fast trig-free 2x2 on Medium, full 3x3 on High/Ultra.
float tgWaterCaustics(vec2 p, float t) {
#if defined(ANTS_WEBGL)
    mat2 cR1 = mat2(0.866, 0.500, -0.500, 0.866);
    mat2 cR2 = mat2(0.500, -0.866, 0.866, 0.500);
    float c1 = texture(u_detailLut, vec3((cR1 * p) * 0.175 + vec2(t * 0.022, -t * 0.015), 2.0)).a;
    float c2 = texture(u_detailLut, vec3((cR2 * p) * 0.215 + vec2(-t * 0.018, t * 0.024) + vec2(0.43, 0.29), 2.0)).a;
)GLSL"
        + R"GLSL(
    return clamp((max(c1, c2 * 0.85) * 0.65 + (c1 * c2) * 0.95) * 1.25, 0.0, 1.35);
#else
    vec2 q = p * 1.38 + vec2(t * 0.14, -t * 0.09);
    q += vec2(tgNoise(p * 0.80 + vec2(t * 0.11, 1.7)), tgNoise(p * 0.80 + vec2(4.3, -t * 0.09))) * 0.48;
    if (u_quality >= 2) {
        q += vec2(sin(p.y * 3.6 + t * 0.88), cos(p.x * 3.4 - t * 0.76)) * 0.14;
        vec2 ip = floor(q);
        vec2 fp = fract(q);
        float d1 = 8.0, d2 = 8.0;
        for (int j = -1; j <= 1; ++j) {
            for (int i = -1; i <= 1; ++i) {
                vec2 nb = vec2(float(i), float(j));
                vec2 h = tgHash2(ip + nb);
                vec2 pt = nb + 0.5 + 0.35 * vec2(sin(t * 1.12 + h.x * 6.28318), cos(t * 1.04 + h.y * 6.28318));
                vec2 diff = pt - fp;
                float dist = dot(diff, diff);
                if (dist < d1) { d2 = d1; d1 = dist; }
                else if (dist < d2) { d2 = dist; }
            }
        }
        float edge = sqrt(d2) - sqrt(d1);
        return clamp(pow(clamp(1.0 - smoothstep(0.0, 0.23, edge), 0.0, 1.0), 2.3) * 1.25, 0.0, 1.35);
    }
    vec2 qs = q - 0.5;
    vec2 ip = floor(qs);
    vec2 fp = fract(qs);
)GLSL"
        + R"GLSL(    float d1 = 8.0, d2 = 8.0;
    for (int j = 0; j <= 1; ++j) {
        for (int i = 0; i <= 1; ++i) {
            vec2 nb = vec2(float(i), float(j));
            vec2 h = tgHash2(ip + nb);
            vec2 ph = fract(h + vec2(t * 0.18, -t * 0.16));
            vec2 tri = abs(ph * 2.0 - 1.0);
            vec2 orb = (tri * tri * (3.0 - 2.0 * tri) - 0.5) * 0.52;
            vec2 diff = nb + orb - fp;
            float dist = dot(diff, diff);
            if (dist < d1) { d2 = d1; d1 = dist; }
            else if (dist < d2) { d2 = dist; }
        }
    }
    float edge = sqrt(d2) - sqrt(d1);
    return clamp(pow(clamp(1.0 - smoothstep(0.0, 0.24, edge), 0.0, 1.0), 2.2) * 1.25, 0.0, 1.35);
#endif
}
#endif

#if defined(TERRAIN_PASS_LAND) || defined(TERRAIN_PASS_BED)

// Fast trig-free, 1-sqrt 2x2 jittered irregular mineral gravel stones: returns vec4(mask, domeH, hueId, rimAo)
vec4 tgGravelLayer(vec2 q, float density) {
#if defined(ANTS_WEBGL)
    vec4 s = texture(u_detailLut, vec3(q * 0.095, 0.0));
    float densScale = clamp(density * 1.25, 0.25, 1.0);
    return vec4(s.r * densScale, s.g * densScale, s.a, s.b * densScale);
#else
    vec2 qs = q - 0.5;
    vec2 ip = floor(qs);
    vec2 fp = fract(qs);
    float bestNorm2 = 64.0;
    float bestId = 0.0;
    for (int j = 0; j <= 1; ++j) {
        for (int i = 0; i <= 1; ++i) {
            vec2 nb = vec2(float(i), float(j));
            vec2 h = tgHash2(ip + nb);
            float present = fract(h.x * 13.37 + h.y * 7.31);
            if (present < (1.0 - density)) continue;
            vec2 dv = fp - (nb + (h - 0.5) * 0.48);
            vec2 av = (h - 0.5) * vec2(1.7, 1.3) + vec2(0.01, 0.02);
            vec2 ax = av * inversesqrt(dot(av, av));
            vec2 rdv = vec2(dot(dv, ax), (dv.x * (-ax.y) + dv.y * ax.x) * (1.0 + 0.52 * present));
            float rad = 0.14 + 0.20 * h.y;
            float normD2 = dot(rdv, rdv) / (rad * rad);
            if (normD2 < bestNorm2) {
                bestNorm2 = normD2;
                bestId = fract(h.x * 3.71 + h.y * 5.19);
            }
        }
    }
    float bestNorm = sqrt(bestNorm2);
    float mask = smoothstep(1.05, 0.68, bestNorm);
    float dome = sqrt(max(0.0, 1.0 - min(bestNorm2, 1.0))) * mask;
    float rimAo = smoothstep(0.74, 1.04, bestNorm) * (1.0 - smoothstep(1.04, 1.46, bestNorm));
    return vec4(mask, dome, bestId, rimAo);
#endif
}

vec3 tgGravelColor(float id) {
#if defined(ANTS_WEBGL)
    // Smooth mineral ramp avoids bilinear edge banding when reading continuousMineralTint from u_detailLut.
    vec3 c0 = vec3(0.115, 0.110, 0.108);
    vec3 c1 = vec3(0.24, 0.255, 0.285);
    vec3 c2 = vec3(0.41, 0.295, 0.195);
    vec3 c3 = vec3(0.50, 0.45, 0.39);
    float t = clamp(id, 0.0, 1.0) * 3.0;
    if (t < 1.0) return mix(c0, c1, t);
    if (t < 2.0) return mix(c1, c2, t - 1.0);
    return mix(c2, c3, t - 2.0);
#else
    if (id < 0.26) return vec3(0.50, 0.45, 0.39);
    if (id < 0.54) return vec3(0.24, 0.255, 0.285);
    if (id < 0.78) return vec3(0.41, 0.295, 0.195);
    return vec3(0.115, 0.110, 0.108);
#endif
}
#endif

#if defined(TERRAIN_PASS_LAND)
vec4 tgMudBubble(vec2 luv, vec2 ctr, float maxR, float per, float ph, float t) {
    float cyc = fract(t / per + ph);
    if (cyc >= 0.44) return vec4(0.0);
    float u = cyc / 0.44;
    float edgeF = smoothstep(0.0, 0.08, min(min(luv.x, 1.0 - luv.x), min(luv.y, 1.0 - luv.y)));
    vec2 dv = luv - ctr;
    float d = length(dv);
    vec2 dir = dv / max(d, 1e-4);
    if (u < 0.54) {
        float g = pow(smoothstep(0.0, 0.54, u), 0.78);
        float q = d / max(maxR * (0.30 + 0.70 * g), 1e-4);
        float dome = sqrt(max(0.0, 1.0 - q * q));
        float inD = smoothstep(1.06, 0.74, q);
        float rim = exp(-pow((q - 1.04) / 0.24, 2.0));
)GLSL"
        + R"GLSL(        return vec4(dir * (inD * (q / max(dome, 0.48)) * (0.36 + 0.38 * g) - rim * 0.14) * edgeF,
                    (smoothstep(1.18, 0.14, q) * (0.50 + 0.45 * g) + rim * 0.18) * edgeF,
                    (rim * 0.10 - inD * dome * 0.12) * edgeF);
    }
    float p = (u - 0.54) / 0.46;
)GLSL"
        + R"GLSL(
    float pit = smoothstep(maxR * 0.94, maxR * 0.16, d) * (1.0 - smoothstep(0.0, 0.54, p)) * edgeF;
    float r1 = mix(maxR * 0.68, maxR * 1.94, p);
    float r2 = mix(maxR * 0.32, maxR * 1.44, p);
    float w1 = maxR * 0.24;
    float w2 = maxR * 0.21;
    float e1 = exp(-pow((d - r1) / w1, 2.0)) * (1.0 - p) * (1.0 - p);
    float e2 = exp(-pow((d - r2) / w2, 2.0)) * (1.0 - p) * smoothstep(0.05, 0.22, p) * 0.75;
    float slope = (-(d - r1) / w1 * e1 - (d - r2) / w2 * e2) * 0.76;
    return vec4(dir * (slope - pit * 0.62 * smoothstep(0.0, maxR * 0.6, d)) * edgeF,
                clamp((e1 + e2) * 0.85 + pit * 0.30, 0.0, 1.0) * edgeF,
                pit * 0.42);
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

// Seamless world-space fractured slate flagstone: returns vec3(hairlineJoint, slabTint, surfaceHeight).
vec3 tgSlateSurface(vec2 wp) {
#if defined(ANTS_WEBGL)
    return texture(u_detailLut, vec3(wp * 0.13, 1.0)).rgb;
#else
    vec2 sp = wp * 0.78;
    vec2 warp = (vec2(tgNoise(sp * 2.2 + vec2(1.7, 5.3)), tgNoise(sp * 2.2 + vec2(8.3, 2.9))) - 0.5) * 0.16;
    vec2 q = sp + warp;
    float d1 = 8.0, d2 = 8.0;
    vec2 bestHash = vec2(0.0);
    vec2 bestO = vec2(0.0);
    if (u_quality >= 2) {
        vec2 cell = floor(q);
        vec2 f = fract(q);
        for (int j = -1; j <= 1; ++j) {
            for (int i = -1; i <= 1; ++i) {
                vec2 g = vec2(float(i), float(j));
                vec2 h = tgHash2(cell + g);
                vec2 o = g + 0.16 + 0.68 * h - f;
                float d = dot(o, o);
                // Keep the two nearest distances without divergent candidate branches.
                bestHash = d < d1 ? h : bestHash;
                bestO = d < d1 ? o : bestO;
                d2 = min(d2, max(d1, d));
                d1 = min(d1, d);
            }
        }
    } else {
        vec2 qs = q - 0.5;
        vec2 cell = floor(qs);
        vec2 f = fract(qs);
        for (int j = 0; j <= 1; ++j) {
            for (int i = 0; i <= 1; ++i) {
                vec2 g = vec2(float(i), float(j));
                vec2 h = tgHash2(cell + g);
                vec2 o = g + (h - 0.5) * 0.58 - f;
                float d = dot(o, o);
                // Keep the two nearest distances without divergent candidate branches.
                bestHash = d < d1 ? h : bestHash;
                bestO = d < d1 ? o : bestO;
                d2 = min(d2, max(d1, d));
                d1 = min(d1, d);
            }
        }
    }
    float bestId = fract(bestHash.x * 7.31 + bestHash.y * 13.17);
    float edge = sqrt(d2) - sqrt(d1);
    if (u_hyperrealism != 0) {
        edge += 0.031*(tgNoise(wp*26.0)-0.5) + 0.019*(tgNoise(wp*63.0)-0.5);
        float face = smoothstep(0.010, 0.062, edge);
        float tilt = dot(-bestO,vec2(bestId-0.5,0.35-bestId))*0.13;
        float cleavage = tgNoise(wp*vec2(3.0,17.0)+bestId*9.0);
        return vec3(face,bestId,mix(0.055,0.72+bestId*0.12+tilt+0.09*cleavage,face));
    }
)GLSL"
        + R"GLSL(    float joint = 1.0 - smoothstep(0.012, 0.042, edge);
    float bevel = smoothstep(0.012, 0.090, edge);
    mat2 sRot = mat2(0.86, 0.50, -0.50, 0.86);
    float strata = tgNoise((sRot * wp) * vec2(1.4, 5.2) + vec2(bestId * 13.7, bestId * 7.1));
    return vec3(joint, bestId, bevel * 0.72 + strata * 0.28);
#endif
}
#endif

)GLSL"
        + kWebShadowPcf
        + R"GLSL(// Deterministic noise-free weighted PCF over hardware 2x2 bilinear depth compare (sampler2DShadow + GL_LINEAR).
float sampleTileShadow(vec3 wp) {
    if (u_useShadowMap == 0) return 1.0;
    vec4 lp = u_lightViewProj * vec4(wp, 1.0);
    vec3 proj = lp.xyz / lp.w * 0.5 + 0.5;
)GLSL"
        + R"GLSL(
    if (proj.x <= 0.002 || proj.x >= 0.998 || proj.y <= 0.002 || proj.y >= 0.998 || proj.z >= 0.999) return 1.0;
#if defined(ANTS_WEBGL)
    float z = proj.z - 0.00045;
    float staticSh;
    if (u_quality <= 0) {
        staticSh = texture(u_shadowMap, vec3(proj.xy, z));
    } else if (u_quality == 1) {
        staticSh = shadowPcf3(u_shadowMap, proj.xy, z, u_shadowTexel);
    } else {
        staticSh = shadowPcf5(u_shadowMap, proj.xy, z, u_shadowTexel);
    }
    if (u_useShadowDynMap == 0) return staticSh;
    float zDyn = proj.z - 0.00065;
    float dynSh = u_quality <= 0
        ? texture(u_shadowDynMap, vec3(proj.xy, zDyn))
        : shadowPcf3(u_shadowDynMap, proj.xy, zDyn, u_shadowDynTexel);
    return min(staticSh, dynSh);
#else
    float softRaw = max(u_shadowSoftness, 1.0);
    if (u_quality <= 0) {
        float z0 = proj.z - 0.00045;
        return texture(u_shadowMap, vec3(proj.xy, z0));
    }
    if (u_quality == 1) {
        float soft = clamp(softRaw, 1.0, 1.75);
        float z1 = proj.z - (0.00045 + 0.00010 * (soft - 1.0));
        float s = u_shadowTexel * soft;
        float vis = texture(u_shadowMap, vec3(proj.xy + vec2( 0.65,  0.25) * s, z1))
                  + texture(u_shadowMap, vec3(proj.xy + vec2(-0.65, -0.25) * s, z1))
                  + texture(u_shadowMap, vec3(proj.xy + vec2(-0.25,  0.65) * s, z1))
                  + texture(u_shadowMap, vec3(proj.xy + vec2( 0.25, -0.65) * s, z1));
        return vis * 0.25;
    }
    // Castano 9-tap bilinear-weighted PCF (5x5 smooth B-spline footprint in 9 taps vs 16/29 taps).
    float sStep = (softRaw > 2.2)
        ? ((u_quality == 2) ? clamp(softRaw * 0.44, 1.0, 1.45) : clamp(softRaw * 0.42, 1.0, 1.40))
        : clamp(softRaw * 0.65, 1.0, 1.35);
    float zc = proj.z - (0.00045 + 0.00014 * max(sStep - 1.0, 0.0));
    float shadowSize = 1.0 / max(u_shadowTexel, 1e-6);
    float texStep = u_shadowTexel * sStep;
    vec2 uv = proj.xy * shadowSize + 0.5;
    vec2 f = fract(uv);
    float uw0 = 4.0 - 3.0 * f.x;
    float uw1 = 7.0;
    float uw2 = 1.0 + 3.0 * f.x;
    float u0 = ((3.0 - 2.0 * f.x) / uw0 - 2.0 - f.x) * texStep;
    float u1 = ((3.0 + f.x) / uw1 - f.x) * texStep;
    float u2 = (f.x / uw2 + 2.0 - f.x) * texStep;
    float vw0 = 4.0 - 3.0 * f.y;
    float vw1 = 7.0;
    float vw2 = 1.0 + 3.0 * f.y;
    float v0 = ((3.0 - 2.0 * f.y) / vw0 - 2.0 - f.y) * texStep;
    float v1 = ((3.0 + f.y) / vw1 - f.y) * texStep;
    float v2 = (f.y / vw2 + 2.0 - f.y) * texStep;
    float vis = uw0 * vw0 * texture(u_shadowMap, vec3(proj.xy + vec2(u0, v0), zc))
              + uw1 * vw0 * texture(u_shadowMap, vec3(proj.xy + vec2(u1, v0), zc))
              + uw2 * vw0 * texture(u_shadowMap, vec3(proj.xy + vec2(u2, v0), zc))
              + uw0 * vw1 * texture(u_shadowMap, vec3(proj.xy + vec2(u0, v1), zc))
              + uw1 * vw1 * texture(u_shadowMap, vec3(proj.xy + vec2(u1, v1), zc))
              + uw2 * vw1 * texture(u_shadowMap, vec3(proj.xy + vec2(u2, v1), zc))
              + uw0 * vw2 * texture(u_shadowMap, vec3(proj.xy + vec2(u0, v2), zc))
              + uw1 * vw2 * texture(u_shadowMap, vec3(proj.xy + vec2(u1, v2), zc))
              + uw2 * vw2 * texture(u_shadowMap, vec3(proj.xy + vec2(u2, v2), zc));
    return vis * (1.0 / 144.0);
#endif
}
)GLSL"
        + R"GLSL(
// 3-State Tactical Fog sampling: R8 fogTex encodes 0.0 (Unexplored), ~0.5 (Explored Shroud), 1.0 (Active Vision).
// Returns vec2(exploredMask, activeVisionMask) with smooth organic edge transitions.
vec2 sampleFogState(vec2 wp) {
    if (u_fogEnabled == 0) return vec2(1.0, 1.0);
    float raw = texture(u_fogTex, clamp(wp / u_mapSize, vec2(0.001), vec2(0.999))).r;
    if (raw > 0.94) return vec2(1.0, 1.0);
    if (raw < 0.03) return vec2(0.0, 0.0);
    float n = (tgNoise(wp * 2.8) - 0.5) * 0.14;
    float f = raw + n;
    float explored = smoothstep(0.08, 0.38, f);
    float activeVis = smoothstep(0.60, 0.90, f);
    return vec2(explored, activeVis);
}

vec3 applyFog3State(vec3 col, vec2 fogSt) {
    if (u_fogEnabled == 0) return col;
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    vec3 shroudCol = mix(vec3(luma), col, 0.44) * vec3(0.38, 0.43, 0.54);
    return mix(shroudCol, col, fogSt.y) * fogSt.x;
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
#if !defined(ANTS_WEBGL)
// Inigo Quilez 3-tap equilateral hex-lattice stochastic texture bombing:
// rotates & translates each cell by random 0..360 deg (with exact inverse normal rotation & textureGrad!)
// so ZERO repeating grid pattern is ever visible across the map.
void tgHexBombPhoto(vec2 uv, float layer, out vec3 outAlb, out vec3 outNrm, out vec3 outRh) {
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    // A grazing flyover spans many texels per pixel. Sample the footprint mip
    // directly to avoid anisotropic fan-out on every layer.
    if (u_isOrtho == 0) {
        float footprint = max(length(dx),length(dy))*float(textureSize(u_photoAlbedoArr,0).x);
        float lod = max(0.0,log2(max(footprint,1.0))-0.85);
        vec3 st = vec3(uv,layer);
        outAlb = textureLod(u_photoAlbedoArr,st,lod).rgb;
        outNrm = normalize(textureLod(u_photoNormalArr,st,lod).xyz*2.0-1.0);
        outRh = textureLod(u_photoRhArr,st,lod).rgb;
        return;
    }
    vec2 s = mat2(1.0, 0.0, -0.57735027, 1.15470054) * uv;
    vec2 i = floor(s);
    vec2 f = fract(s);
    vec2 v1 = i;
    vec2 v2 = i + vec2(1.0, 1.0);
    vec2 v3 = (f.x > f.y) ? (i + vec2(1.0, 0.0)) : (i + vec2(0.0, 1.0));
    float b1 = 1.0 - max(f.x, f.y);
    float b2 = min(f.x, f.y);
    float b3 = abs(f.x - f.y);
    vec3 bRaw = max(vec3(b1, b2, b3), vec3(1e-4));
    vec3 bw = bRaw * bRaw * sqrt(bRaw);
    bw /= (bw.x + bw.y + bw.z);
)GLSL"
        + R"GLSL(
    vec2 verts[3] = vec2[3](v1, v2, v3);
    float ws[3] = float[3](bw.x, bw.y, bw.z);
    outAlb = vec3(0.0);
    outNrm = vec3(0.0);
    outRh = vec3(0.0);
    float wSum = 0.0;
    for (int k = 0; k < 3; ++k) {
        if (ws[k] < 0.008) continue;
        vec2 h = tgHash2(verts[k] + vec2(layer * 17.3, layer * 9.1));
        float ang = h.x * 6.2831853;
        float cs = cos(ang), sn = sin(ang);
        mat2 rot = mat2(cs, -sn, sn, cs);
        vec2 ruv = rot * uv + h;
        vec2 rdx = rot * dx;
        vec2 rdy = rot * dy;
        vec3 a = textureGrad(u_photoAlbedoArr, vec3(ruv, layer), rdx, rdy).rgb;
        vec3 n = textureGrad(u_photoNormalArr, vec3(ruv, layer), rdx, rdy).xyz * 2.0 - 1.0;
        vec2 nRot = vec2(cs * n.x + sn * n.y, -sn * n.x + cs * n.y);
        vec3 rh = textureGrad(u_photoRhArr, vec3(ruv, layer), rdx, rdy).rgb;
        outAlb += a * ws[k];
        outNrm += vec3(nRot, n.z) * ws[k];
        outRh += rh * ws[k];
        wSum += ws[k];
    }
    float invW = 1.0 / max(wSum, 1e-4);
    outAlb *= invW;
    outRh *= invW;
    outNrm = normalize(outNrm);
}
#endif
)GLSL"
        + R"GLSL(
#if defined(TERRAIN_PASS_WATER) && !defined(ANTS_WEBGL)
float pondHeight(vec2 p) {
    vec2 a = mat2(0.8,0.6,-0.6,0.8) * p * 3.8 + vec2(0.36,-0.68)*u_time;
    vec2 b = mat2(0.6,-0.8,0.8,0.6) * p * 7.6 - vec2(0.69,0.32)*u_time;
    return 0.032*tgNoise(a) + 0.011*tgNoise(b);
}
#endif
)GLSL"
        + R"GLSL(
#if !defined(ANTS_WEBGL)
// Keep surface transmission and the submerged bed's chromatic attenuation in sync.
// The short wet lip leads into blue water even in one-tile channels.
float pondOpticalDepth(float depth, float viewY) {
    float path = depth * mix(1.0, 3.4, smoothstep(0.09,0.46,depth));
    return (path + 0.085*smoothstep(0.0,0.092,depth)*(1.0-smoothstep(0.10,0.26,depth))) / max(viewY,0.45);
}
#endif
// VOLCANO.LVL (#418): the rounded terrace rim, the 0.5 iso-line of the four-tap bilinear rim field
// (volcano_rim.hpp computes the same field for the cliff walls).
float volcanoRim(vec2 p) {
    vec2 sz = max(u_mapSize, vec2(1.0));
    float s = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 o = vec2((i == 0 || i == 2) ? -0.42 : 0.42, i < 2 ? -0.42 : 0.42);
        s += texture(u_elevTex, (p + o) / sz).r;
    }
    return s * 0.25;
}
void main() {
    vec2 p = clamp(v_worldPos.xz, vec2(0.0), u_mapSize - vec2(1e-4));

    if (u_hasSimElev == 2) {
        float n = float(textureSize(u_elevTex, 0).y);
        vec4 e = texture(u_elevTex, vec2(0.5, (0.5 + (n-1.0)*p.y/u_mapSize.y)/n));
        vec2 bank = (e.rb + e.ga / 256.0) * 255.0;
        if (p.x > bank.x && u_mapSize.x - p.x > bank.y) discard;
    }
    if (u_hasSimElev == 3 && volcanoRim(v_worldPos.xz) < 0.5) discard;
#if defined(TERRAIN_PASS_BED)
    vec2 fogSt = sampleFogState(p);
    if (u_fogEnabled != 0 && fogSt.x < 0.005) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    float fw = max(length(fwidth(p)), 1e-4);
    float aaPeb = 1.0 - smoothstep(0.040, 0.140, fw);

    float b0 = sampleMaskRaw(p).a;
    float rawDepth = b0;
    if (u_quality >= 1) {
        if (u_quality == 1) {
            float b1 = 0.25 * (
                sampleMaskRaw(p + vec2(0.95, 0.62)).a + sampleMaskRaw(p - vec2(0.95, 0.62)).a +
                sampleMaskRaw(p + vec2(-0.62, 0.95)).a + sampleMaskRaw(p - vec2(-0.62, 0.95)).a);
            rawDepth = b0 * 0.36 + b1 * 0.64;
        } else {
            float b1 = 0.25 * (
                sampleMaskRaw(p + vec2(0.62, 0.44)).a + sampleMaskRaw(p - vec2(0.62, 0.44)).a +
                sampleMaskRaw(p + vec2(-0.44, 0.62)).a + sampleMaskRaw(p - vec2(-0.44, 0.62)).a);
            float b2 = 0.25 * (
)GLSL"
        + R"GLSL(                sampleMaskRaw(p + vec2(1.48, 0.72)).a + sampleMaskRaw(p - vec2(1.48, 0.72)).a +
                sampleMaskRaw(p + vec2(-0.72, 1.48)).a + sampleMaskRaw(p - vec2(-0.72, 1.48)).a);
            rawDepth = b0 * 0.22 + b1 * 0.36 + b2 * 0.42;
        }
    }
    float bathyVar = (tgNoise(p * 0.46 + vec2(4.2, 1.9)) - 0.5) * 0.16;
    float bedDepth = smoothstep(0.28, 0.995, rawDepth + bathyVar);

    vec3 bedWave = tgWaterWaves(p, u_time, aaPeb * 0.65);
    vec2 pRefr = p + bedWave.xy * mix(0.06, 0.14, bedDepth);

    float bedMacro = tgNoise(pRefr * 0.74 + vec2(2.1, 4.3));
    float bedMed = tgNoise(pRefr * 2.35 + vec2(7.3, 1.8));
    float sandRip = 0.5 + 0.5 * sin(pRefr.x * 4.8 + pRefr.y * 3.1 + bedMacro * 3.8);
    float bedTex = bedMacro * 0.50 + bedMed * 0.28 + sandRip * 0.22;

    vec3 shallowSand = mix(vec3(0.115, 0.112, 0.082), vec3(0.205, 0.188, 0.132), bedTex);
    vec3 deepSilt = mix(vec3(0.022, 0.056, 0.064), vec3(0.048, 0.088, 0.086), bedTex);
    vec3 bedAlbedo = mix(shallowSand, deepSilt, smoothstep(0.08, 0.88, bedDepth));
    if (u_quality >= 1 && aaPeb > 0.03) {
        vec4 peb = tgGravelLayer(pRefr * 3.8, mix(0.72, 0.42, bedDepth));
        vec3 pebCol = tgGravelColor(peb.z) * vec3(0.54, 0.58, 0.52) * (0.82 + 0.30 * peb.y);
        bedAlbedo *= (1.0 - peb.w * aaPeb * 0.22);
        bedAlbedo = mix(bedAlbedo, pebCol, peb.x * aaPeb * mix(0.64, 0.32, bedDepth));
    }

    float bedSh = sampleTileShadow(v_worldPos);
    float sunUp = clamp(u_keyDir.y, 0.18, 1.0);
    float directSunSharp = mix(0.32, 1.0, smoothstep(0.42, 0.74, u_shadowStrength));
    float caust = (u_quality >= 1)
        ? tgWaterCaustics(pRefr, u_time) * bedSh * directSunSharp * mix(1.0, 0.34, bedDepth) * (0.45 + 0.55 * aaPeb)
        : 0.0;
    vec3 bedLight = u_keyColor * (0.36 * mix(1.0 - u_shadowStrength * 0.84, 1.0, bedSh) * (0.52 + 0.48 * sunUp)) +
                    u_skyColor * 0.24 * u_lightMix.x + u_fillColor * 0.14;
    vec3 caustGlow = u_keyColor * vec3(0.76, 1.04, 1.00) * (caust * 0.42 * (0.45 + 0.55 * sunUp));
    vec3 bedLit = bedAlbedo * bedLight + (bedAlbedo * 0.62 + vec3(0.036, 0.072, 0.078)) * caustGlow;

    float optD = mix(0.45, 2.55, bedDepth);
    vec3 trans = exp(-vec3(1.22, 0.42, 0.24) * optD);
)GLSL"
        + R"GLSL(
    vec3 scatterAlbedo = mix(vec3(0.012, 0.125, 0.155), vec3(0.004, 0.052, 0.118), bedDepth);
    if (u_snowParams.x > 0.001) {
        vec3 winterScatter = mix(vec3(0.010, 0.088, 0.168), vec3(0.004, 0.036, 0.126), bedDepth);
        scatterAlbedo = mix(scatterAlbedo, winterScatter, clamp(u_snowParams.x, 0.0, 1.0) * 0.72);
    }
    vec3 scatterLight = u_keyColor * (0.16 * mix(0.50, 1.0, bedSh) * (0.48 + 0.52 * sunUp)) +
                        u_skyColor * 0.30 * u_lightMix.x + u_fillColor * 0.14;
    vec3 bedCol = vec3(0.0);
    if (u_hyperrealism != 0) {
        // Crystal-clear 55-deg overhead backyard pond bed: sunlit submerged sandy/pebble bed refracted by ripples,
        // crisp yet natural golden-white refracted sunlight caustic filaments dancing on the submerged stones,
        // transitioning via Beer-Lambert depth absorption from crystal-clear shallow rims to rich deep emerald-teal!
        vec3 hyperShallow = mix(vec3(0.165, 0.132, 0.088), vec3(0.280, 0.224, 0.148), bedTex);
        vec3 hyperDeep = mix(vec3(0.012, 0.072, 0.095), vec3(0.024, 0.118, 0.142), bedTex);
        vec3 hBedAlb = mix(hyperShallow, hyperDeep, smoothstep(0.04, 0.86, bedDepth));
        if (u_quality >= 1 && aaPeb > 0.03) {
            vec4 hPeb = tgGravelLayer(pRefr * 4.2, mix(0.84, 0.44, bedDepth));
            vec3 hPebCol = tgGravelColor(hPeb.z) * vec3(0.62, 0.58, 0.50) * (0.78 + 0.38 * hPeb.y);
            hBedAlb *= (1.0 - hPeb.w * aaPeb * 0.28);
            hBedAlb = mix(hBedAlb, hPebCol, hPeb.x * aaPeb * mix(0.78, 0.38, bedDepth));
        }
        // Subtle physically refracted warm sunlit caustic filaments projected onto the submerged bottom bed
        vec2 cUv1 = pRefr * 2.3 + vec2(u_time * 0.14, -u_time * 0.10);
        vec2 cUv2 = mat2(0.80, -0.60, 0.60, 0.80) * (pRefr * 3.1) + vec2(-u_time * 0.11, u_time * 0.15);
        float cw1 = tgNoise(cUv1 + bedWave.xy * 0.75);
        float cw2 = tgNoise(cUv2 - bedWave.xy * 0.75);
        float solarFil = pow(clamp(1.0 - abs(cw1 - cw2) * 3.2, 0.0, 1.0), 3.4) * bedSh * mix(1.0, 0.38, bedDepth) * (0.50 + 0.50 * aaPeb);
        vec3 hBedLit = hBedAlb * (bedLight * 1.15) + (hBedAlb * 0.85 + vec3(0.055, 0.075, 0.065)) * u_keyColor * vec3(1.05, 1.00, 0.86) * (solarFil * 0.78);
        float hOptD = mix(0.14, 1.85, bedDepth);
        vec3 hTrans = exp(-vec3(1.32, 0.48, 0.34) * hOptD);
        vec3 hScatter = mix(vec3(0.014, 0.095, 0.115), vec3(0.005, 0.058, 0.108), bedDepth);
        bedCol = hBedLit * hTrans + hScatter * scatterLight * (1.0 - hTrans);
    } else {
        bedCol = bedLit * trans + scatterAlbedo * scatterLight * (1.0 - trans);
    }
    vec3 outBed = applyFog3State(applyFlyoverHaze(u_hyperrealism != 0 ? bedCol * 1.12 * u_lightMix.z : tgToSrgb(tgAces(bedCol * 1.12 * u_lightMix.z)), v_worldPos), fogSt);
    fragColor = vec4(outBed, 1.0);
    return;
)GLSL"
        + R"GLSL(
#elif defined(TERRAIN_PASS_WATER)
#if !defined(ANTS_WEBGL)
    if (u_hyperrealism != 0) {
        float depth = max(0.0, u_waterY - v_ground.x);
        if (depth <= 0.0) discard;
        vec2 fogSt = sampleFogState(p);
        if (u_fogEnabled != 0 && fogSt.x < 0.005) discard;
        vec3 V = normalize(u_isOrtho != 0 ? u_viewDir : u_cameraPos - v_worldPos);
        float sh = sampleTileShadow(v_worldPos);
        const float eps = 0.06;
        vec2 dx = vec2(eps,0.0);
        float scale = mix(0.18,1.0,smoothstep(0.0,0.13,depth)) / (2.0*eps);
        float dhdx = (pondHeight(p+dx) - pondHeight(p-dx))*scale;
        float dhdz = (pondHeight(p+dx.yx) - pondHeight(p-dx.yx))*scale;
        vec3 N = normalize(vec3(-dhdx,1.0,-dhdz));
        float wakeSheen = 0.0;
        if (u_stormParams.w > 0.001) {
            vec3 rainRip = tgRainRipples(p, u_stormParams.z, u_stormParams.w);
            N = normalize(N + vec3(rainRip.x, 0.0, rainRip.y) * 0.36);
            wakeSheen = max(wakeSheen, rainRip.z * 0.86);
        }
        if (u_rippleCount > 0) {
            for (int i = 0; i < 8; ++i) {
                if (i >= u_rippleCount) break;
                vec4 rp = u_ripples[i];
                float d = length(p - rp.xy);
                float maxR = max(rp.w, 0.55);
                if (d < maxR) {
                    float collar = (1.0 - smoothstep(0.05, 0.20, d)) * smoothstep(0.01, 0.04, d);
                    float r1 = fract(u_time * 0.92 + rp.z) * maxR;
    )GLSL"
        + R"GLSL(
                    float r2 = fract(u_time * 0.92 + rp.z + 0.5) * maxR;
                    float ring1 = exp(-pow(abs(d - r1) / 0.052, 2.0)) * (1.0 - r1 / maxR);
                    float ring2 = exp(-pow(abs(d - r2) / 0.052, 2.0)) * (1.0 - r2 / maxR);
                    float wake = clamp(collar * 0.36 + (ring1 + ring2) * 0.55, 0.0, 1.0);
                    wakeSheen = max(wakeSheen, wake);
                    if (d > 0.02) {
                        vec2 rDir = (p - rp.xy) / d;
                        float slope1 = -(d - r1) / 0.052 * ring1;
                        float slope2 = -(d - r2) / 0.052 * ring2;
                        N = normalize(N + vec3(rDir.x, 0.0, rDir.y) * ((slope1 + slope2) * 0.28));
                    }
                }
            }
        }
        vec3 R = reflect(-V, N);
        vec3 sky = u_skyColor;
        if (u_hasHdri != 0) {
            vec2 uv = vec2(atan(R.z,R.x)*0.15915494+0.5, acos(clamp(R.y,-1.0,1.0))*0.31830989);
            sky = textureLod(u_hdriTex, uv, 1.65).rgb;
            sky /= 1.0 + sky * 0.14;
        }
        float canopy = smoothstep(0.40,0.72,tgNoise(p*0.52+R.xz*1.7));
        sky *= mix(vec3(1.0), vec3(0.42,0.55,0.37), canopy);
        float fres = 0.02 + 0.98 * pow(1.0-clamp(dot(N,V),0.0,1.0),5.0);
        float optD = pondOpticalDepth(depth, V.y);
        vec3 trans = exp(-vec3(2.4,1.5,1.1)*optD);
        vec3 scatter = mix(vec3(0.018,0.013,0.007), vec3(0.004,0.022,0.026), smoothstep(0.0,0.14,optD));
        scatter = mix(scatter,vec3(0.002,0.014,0.022),smoothstep(0.14,0.48,depth));
        float shoreFade = smoothstep(0.0,0.040,depth);
        float meniscus = smoothstep(0.003,0.010,depth)*(1.0-smoothstep(0.010,0.024,depth));
        float sun = tgDggx(max(dot(N,normalize(V+u_keyDir)),0.0),0.034);
        vec3 energy = scatter*(1.0-trans)*(1.0-fres)*mix(0.58,1.0,sh)
                    + shoreFade*sky*(fres+0.05*wakeSheen)*u_lightMix.x
                    + shoreFade*u_keyColor*sh*(min(2.8,sun*0.018)+meniscus*0.009*tgNoise(p*7.6-vec2(0.69,0.32)*u_time));
        // Isotropic backyard-pond ripple shimmer (equal x/z frequencies, zero stretched bands).
        float rip = tgNoise(p*6.1+vec2(0.41,-0.29)*u_time)*0.6+tgNoise(p*11.7-vec2(0.33,0.47)*u_time)*0.4;
        energy *= 0.90+0.20*rip;
        for (int i=0; i<8; ++i) {
            if (i >= u_glowCount) break;
            vec4 g = u_glows[i];
            vec3 d = vec3(g.x,0.62,g.y)-v_worldPos;
            float spec = tgDggx(max(dot(N,normalize(normalize(d)+V)),0.0),0.085);
            energy += shoreFade*u_glowColors[i]*g.w*exp(-dot(d,d)/max(0.4,g.z*g.z))*min(2.0,spec*0.045);
        }
        // The bed carries the chromatic residual. Alpha handles the common transmission.
        float opacity = 1.0 - trans.b*(1.0-fres);
        vec3 color = applyFlyoverHaze(energy*u_lightMix.z/max(opacity,0.18),v_worldPos);
        if (u_gridAlpha > 0.001) {
            vec2 d = abs(fract(p-0.5)-0.5)/max(fwidth(p),vec2(1e-4));
            color = mix(color,u_gridColor,(1.0-clamp(min(d.x,d.y),0.0,1.0))*u_gridAlpha);
        }
        fragColor = vec4(applyFog3State(color,fogSt),opacity*shoreFade*fogSt.x);
        return;
    }
#endif
    // Fast early-out for dry land pixels during translucent water pass (before fog/fwidth/noise!)
    float rawMaskW = sampleMaskRaw(p).a;
    if (rawMaskW < 0.30) discard;

    vec2 fogSt = sampleFogState(p);
    if (u_fogEnabled != 0 && fogSt.x < 0.005) discard;

)GLSL"
        + R"GLSL(    float waterW = rawMaskW;

    float fw = max(length(fwidth(p)), 1e-4);
    float aaPeb = 1.0 - smoothstep(0.040, 0.140, fw);
    vec3 V = (u_isOrtho != 0) ? normalize(u_viewDir) : normalize(u_cameraPos - v_worldPos);
    float sh = sampleTileShadow(v_worldPos);

)GLSL"
        + R"GLSL(    float w0 = rawMaskW;
    float wDeep = smoothstep(0.16, 0.96, w0);
    if (u_quality >= 1) {
        if (u_quality == 1) {
            float w1 = 0.25 * (
                sampleMaskRaw(p + vec2(0.95, 0.62)).a + sampleMaskRaw(p - vec2(0.95, 0.62)).a +
                sampleMaskRaw(p + vec2(-0.62, 0.95)).a + sampleMaskRaw(p - vec2(-0.62, 0.95)).a);
            wDeep = smoothstep(0.16, 0.96, w0 * 0.36 + w1 * 0.64);
        } else {
            float w1 = 0.25 * (
                sampleMaskRaw(p + vec2(0.62, 0.44)).a + sampleMaskRaw(p - vec2(0.62, 0.44)).a +
                sampleMaskRaw(p + vec2(-0.44, 0.62)).a + sampleMaskRaw(p - vec2(-0.44, 0.62)).a);
            float w2 = 0.25 * (
                sampleMaskRaw(p + vec2(1.48, 0.72)).a + sampleMaskRaw(p - vec2(1.48, 0.72)).a +
                sampleMaskRaw(p + vec2(-0.72, 1.48)).a + sampleMaskRaw(p - vec2(-0.72, 1.48)).a);
            wDeep = smoothstep(0.16, 0.96, w0 * 0.22 + w1 * 0.36 + w2 * 0.42);
        }
    }

    vec3 wave = tgWaterWaves(p, u_time, aaPeb);
    float shoreCalm = mix(0.52, 1.0, smoothstep(0.32, 0.62, waterW));
    vec2 waveGrad = wave.xy * (0.86 * shoreCalm);
    vec3 N = normalize(vec3(-waveGrad.x, 1.0, -waveGrad.y));

    float wakeSheen = 0.0;
    if (u_stormParams.w > 0.001) {
        vec3 rainRip = tgRainRipples(p, u_stormParams.z, u_stormParams.w);
        N = normalize(N + vec3(rainRip.x, 0.0, rainRip.y) * 0.36);
        wakeSheen = max(wakeSheen, rainRip.z * 0.86);
    }
    if (u_rippleCount > 0) {
        for (int i = 0; i < 8; ++i) {
            if (i >= u_rippleCount) break;
            vec4 rp = u_ripples[i];
            float d = length(p - rp.xy);
            float maxR = max(rp.w, 0.55);
            if (d < maxR) {
                float collar = smoothstep(0.20, 0.05, d) * smoothstep(0.01, 0.04, d);
                float r1 = fract(u_time * 0.92 + rp.z) * maxR;
)GLSL"
        + R"GLSL(
                float r2 = fract(u_time * 0.92 + rp.z + 0.5) * maxR;
                float ring1 = exp(-pow((d - r1) / 0.052, 2.0)) * (1.0 - r1 / maxR);
                float ring2 = exp(-pow((d - r2) / 0.052, 2.0)) * (1.0 - r2 / maxR);
                float wake = clamp(collar * 0.36 + (ring1 + ring2) * 0.55, 0.0, 1.0);
                wakeSheen = max(wakeSheen, wake);
                if (d > 0.02) {
                    vec2 rDir = (p - rp.xy) / d;
                    float slope1 = -(d - r1) / 0.052 * ring1;
                    float slope2 = -(d - r2) / 0.052 * ring2;
                    N = normalize(N + vec3(rDir.x, 0.0, rDir.y) * ((slope1 + slope2) * 0.28));
                }
            }
        }
    }

    float lapWave = (wave.z - 0.45) * 0.024;
    float shoreAlpha = smoothstep(0.32, 0.48, waterW + lapWave);
    float meniscus = smoothstep(0.33, 0.43, waterW + lapWave) * (1.0 - smoothstep(0.46, 0.54, waterW + lapWave));

    vec3 shallowTint = vec3(0.008, 0.088, 0.112);
    vec3 midTint = vec3(0.004, 0.052, 0.104);
    vec3 deepTint = vec3(0.002, 0.024, 0.078);
    vec3 waterBody = mix(mix(shallowTint, midTint, smoothstep(0.0, 0.52, wDeep)), deepTint, smoothstep(0.42, 1.0, wDeep));
    if (u_snowParams.x > 0.001) {
        vec3 iceShallow = vec3(0.016, 0.082, 0.152);
        vec3 iceMid = vec3(0.008, 0.046, 0.132);
        vec3 iceDeep = vec3(0.004, 0.022, 0.098);
        vec3 winterBody = mix(mix(iceShallow, iceMid, smoothstep(0.0, 0.52, wDeep)), iceDeep, smoothstep(0.42, 1.0, wDeep));
        waterBody = mix(waterBody, winterBody, clamp(u_snowParams.x, 0.0, 1.0) * 0.85);
    }
    waterBody *= (0.86 + 0.28 * wave.z);

)GLSL"
        + R"GLSL(    float NoL = max(dot(N, u_keyDir), 0.0);
    float NoF = max(dot(N, u_fillDir), 0.0);
    float NoV = clamp(dot(N, V), 0.02, 1.0);
    float omV = 1.0 - NoV;
    float omV2 = omV * omV;
    float fresPhys = 0.02 + 0.98 * (omV2 * omV2 * omV);
    float fres = clamp(fresPhys + 0.85 * omV2, 0.025, 0.95);

    vec3 R = reflect(-V, N);
    float rElev = clamp(R.y, 0.0, 1.0);
    vec3 skyZenith = u_skyColor * 0.72 + u_fillColor * 0.25;
    vec3 skyHorizon = u_skyColor * 1.08 + u_keyColor * 0.16;
    vec3 reflSky = mix(skyHorizon, skyZenith, sqrt(rElev));
    float sunRefl = max(dot(R, u_keyDir), 0.0);
    float sr2 = sunRefl * sunRefl;
    float sr4 = sr2 * sr2;
    float sr5 = sr4 * sunRefl;
    float sr10 = sr5 * sr5;
    float sr20 = sr10 * sr10;
    float stormOvercast = 1.0 - clamp(u_stormParams.x, 0.0, 1.0) * 0.65 - clamp(u_snowParams.x, 0.0, 1.0) * 0.40;
    // Gentle sky-lobe tint (kept subtle so direct-mirror presets like Moonlight/Snow never wash out the pond).
    reflSky += u_keyColor * (sr5 * 0.07 + sr20 * 0.12) * sh * max(stormOvercast, 0.15);
    reflSky *= mix(0.46, 1.0, sh);

    vec3 H = normalize(u_keyDir + V);
    float NoH = max(dot(N, H), 0.0);
    // Soft-knee energy-conserving specular glints modulated by wavelet slope so even when light crosses the
    // 53-deg camera's mirror reflection angle (Moonlight, Snow, Storm), ponds shimmer delicately instead of glaring white.
    float crestBreak = 0.38 + 0.62 * smoothstep(0.04, 0.24, length(waveGrad));
    float rawTight = tgDggx(NoH, 0.072) * 0.042 * sh * (0.55 + 0.45 * aaPeb) * crestBreak;
    float rawBroad = tgDggx(NoH, 0.175) * 0.026 * sh * (0.65 + 0.35 * crestBreak);
    float specTight = rawTight / (1.0 + rawTight * 1.15);
)GLSL"
        + R"GLSL(
    float specBroad = rawBroad / (1.0 + rawBroad * 1.25);
    float specTotal = (specTight + specBroad) * smoothstep(0.34, 0.52, waterW) *
                      mix(1.0, 0.42, clamp(u_stormParams.x, 0.0, 1.0)) *
                      mix(1.0, 0.68, clamp(u_snowParams.x, 0.0, 1.0));

    float shShade = mix(1.0 - u_shadowStrength * 0.80, 1.0, sh);
    vec3 bodyLit = waterBody * (u_keyColor * (NoL / max(u_keyDir.y, 0.28)) * shShade * 0.28 +
                                u_skyColor * 0.22 * u_lightMix.x + u_fillColor * NoF * 0.12);
    vec3 surfaceLit = bodyLit + reflSky * (fres * 1.22 * u_lightMix.x) + u_keyColor * (specTotal * 0.68);
    surfaceLit += (u_skyColor * 0.10 * u_lightMix.x + u_keyColor * (0.03 * sh)) * meniscus;
    surfaceLit += (u_skyColor * 0.45 * u_lightMix.x + u_keyColor * (0.20 * sh)) * wakeSheen * 0.58;
    if (u_stormParams.w > 0.001) {
        surfaceLit += (u_skyColor * (0.48 + 0.55 * u_stormParams.y) + vec3(0.18, 0.24, 0.30)) * wakeSheen * 0.44;
    }
    if (u_snowParams.x > 0.001) {
        float sCov = clamp(u_snowParams.x, 0.0, 1.0);
        float rimN = tgNoise(p * 2.6 + vec2(4.1, 9.3)) * 0.65 + tgNoise(p * 6.4 + vec2(1.7, 3.2)) * 0.35;
        float iceRim = smoothstep(0.45, 0.52, waterW) * (1.0 - smoothstep(0.56, 0.72 + rimN * 0.12, waterW));
        iceRim *= smoothstep(0.24, 0.72, rimN) * sCov;
        vec3 frostRimLit = vec3(0.76, 0.88, 0.98) * (u_keyColor * (0.22 * mix(0.62, 1.0, sh)) + u_skyColor * (0.34 * u_lightMix.x));
        surfaceLit = mix(surfaceLit, frostRimLit, iceRim * 0.78);
        wakeSheen = max(wakeSheen, iceRim * 0.48);
    }

    if (u_glowCount > 0) {
        for (int i = 0; i < 8; ++i) {
            if (i >= u_glowCount) break;
            vec4 glw = u_glows[i];
            float gd = length(p - glw.xy) / max(glw.z, 0.25);
            float flick = 0.86 + 0.14 * sin(u_time * 10.5 + float(i) * 2.3);
            surfaceLit += (waterBody + vec3(0.08)) * u_glowColors[i] * exp(-gd * gd * 2.1) * glw.w * flick;
        }
    }

)GLSL"
        + R"GLSL(    float shadowAlpha = (1.0 - sh) * u_shadowStrength * 0.36;
    float baseAlpha = mix(0.10, 0.20, max(wDeep, 0.78 * shoreAlpha));
    float reflAlpha = clamp(fres * 1.18, 0.0, 0.56);
    float specAlpha = clamp(specTotal * 0.36, 0.0, 0.32);
    float surfAlpha = clamp(max(baseAlpha + shadowAlpha, reflAlpha) + specAlpha + wakeSheen * 0.32, 0.0, 0.90);
    float outAlpha = shoreAlpha * surfAlpha * fogSt.x;
)GLSL"
        + R"GLSL(
#if defined(ANTS_WEBGL)
    if (u_hyperrealism != 0) {
        surfaceLit += reflSky*(0.42*fres*u_lightMix.x)+u_keyColor*(0.63*specTotal);
    }
#endif
    vec3 outCol = applyFlyoverHaze(u_hyperrealism != 0 ? surfaceLit * (1.16 / max(0.42, sqrt(max(surfAlpha, 0.10)))) * u_lightMix.z : tgToSrgb(tgAces(surfaceLit * (1.16 / max(0.42, sqrt(max(surfAlpha, 0.10)))) * u_lightMix.z)), v_worldPos);
    if (u_gridAlpha > 0.001) {
        vec2 gridD = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(1e-4));
        float line = 1.0 - clamp(min(gridD.x, gridD.y), 0.0, 1.0);
        outCol = mix(outCol, u_gridColor, clamp(line * u_gridAlpha * 0.75, 0.0, 0.55));
    }
    fragColor = vec4(applyFog3State(outCol, fogSt), outAlpha);
    return;

)GLSL"
        + R"GLSL(#else
    // Classic terrain cuts out the bed. Desktop displacement includes it in this pass.
#if defined(ANTS_WEBGL) && !defined(TERRAIN_LAND_FULL)
    // replaces 10-25 per-frame procedural mask/noise/biome/gravel/slate operations.
    vec2 fogSt = sampleFogState(p);
    if (u_fogEnabled != 0 && fogSt.x < 0.005) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec2 chunkUv = clamp((p - v_chunkOrigin + vec2(u_chunkHalo)) / u_chunkSpan, vec2(0.002), vec2(0.998));
    mediump vec4 baked = texture(u_bakedLandArray, vec3(chunkUv, v_chunkLayer));
    if (baked.a < 0.22) discard;

    mediump vec3 albedo = baked.rgb * baked.rgb;
    mediump float rough = clamp((baked.a - 0.25) * (1.0 / 0.75), 0.22, 0.96);
    mediump float specBoost = mix(0.145, 0.022, clamp((rough - 0.26) * 1.55, 0.0, 1.0));
    mediump vec3 N = normalize(v_geoNormal);

    vec2 cell = floor(p);
    float scorchFlag = texture(u_mapTex, (cell + 0.5) / u_mapSize).g;
    if (scorchFlag > 0.5) {
        vec2 localUv = fract(p);
        float scorch = smoothstep(0.62, 0.18, length(localUv - vec2(0.5)));
        albedo = mix(albedo, vec3(0.025, 0.018, 0.014), scorch * 0.82);
        rough = mix(rough, 0.92, scorch);
    }

    mediump float stormPuddle = 0.0;
    mediump float snowMask = 0.0;
    if (u_stormParams.x > 0.001) {
        mediump float sWet = clamp(u_stormParams.x, 0.0, 1.0);
        mediump float pField = tgNoise(p * 0.62 + vec2(3.7, 8.9));
        stormPuddle = smoothstep(0.58, 0.74, pField) * (1.0 - clamp(scorchFlag, 0.0, 1.0)) * sWet;
        albedo *= mix(1.0, 0.68, sWet);
        albedo = mix(albedo, albedo * vec3(0.44, 0.50, 0.60), stormPuddle);
        rough = mix(mix(rough, max(0.26, rough * 0.58), sWet), 0.12, stormPuddle);
        specBoost = mix(mix(specBoost, max(specBoost * 1.55, 0.12), sWet), 0.32, stormPuddle);
    }
    if (u_snowParams.x > 0.001) {
        mediump float sCov = clamp(u_snowParams.x, 0.0, 1.0);
        mediump float drift = tgNoise(p * 0.32 + vec2(4.2, 11.7)) * 0.65 + tgNoise(p * 1.10 + vec2(6.3, 2.9)) * 0.35;
        mediump float mudW = texture(u_maskArray, vec3(chunkUv, v_chunkLayer)).r;
        mediump float mudClear = 1.0 - smoothstep(0.12, 0.55, mudW) * 0.88;
        snowMask = clamp(smoothstep(0.22, 0.76, drift + 0.12) * 0.82 * mudClear * (1.0 - clamp(scorchFlag, 0.0, 1.0)) * sCov, 0.0, 0.92);
        mediump vec3 snowCol = mix(vec3(0.52, 0.64, 0.82), vec3(0.84, 0.90, 0.97), drift);
        albedo = mix(albedo, snowCol, snowMask);
        rough = mix(rough, 0.66, snowMask);
        specBoost = mix(specBoost, 0.10, snowMask);
    }

)GLSL"
        + R"GLSL(    if (u_quality >= 1) {
        float fw = max(length(fwidth(p)), 1e-4);
        float aaFine = 1.0 - smoothstep(0.025, 0.095, fw);
        mediump float detailW = aaFine * (1.0 - snowMask * 0.85) * (1.0 - stormPuddle * 0.90);
        if (detailW > 0.01) {
            // Single hardware-filtered fetch from u_detailLut layer 0 (pebble mask, domeH, rimAO, mineralTint)
            // adds PC-sharp zoomed-in micro-grain contrast and subtle normal relief without Voronoi ALU.
            mediump vec4 dLut = texture(u_detailLut, vec3(p * 0.42, 0.0));
            mediump float micro = tgNoise(p * 14.5);
            mediump float grain = (dLut.g - 0.42) * 0.15 - dLut.b * 0.10 + (dLut.a - 0.5) * 0.10;
)GLSL"
        + R"GLSL(
            albedo *= mix(1.0, clamp(0.95 + 0.10 * micro + grain, 0.80, 1.22), detailW);
            rough = clamp(rough + (dLut.b - dLut.g) * 0.08 * detailW, 0.22, 0.96);
            mediump vec2 nOff = vec2((dLut.g - 0.5) * 0.22 + (dLut.a - 0.5) * 0.14,
                                     (dLut.r - 0.5) * 0.18 - dLut.b * 0.12) * detailW;
            N = normalize(vec3(N.x + nOff.x, N.y, N.z + nOff.y));
        }
    }

    mat2 cRot = mat2(0.80, 0.60, -0.60, 0.80);
    vec2 cloudP = cRot * (p * 0.046) - vec2(u_time * 0.030, u_time * 0.017);
    mediump float canopy = smoothstep(0.32, 0.74, tgNoise(cloudP));
    mediump float dappleSun = mix(0.78, 1.14, canopy);
    mediump vec3 dappleTint = mix(vec3(0.91, 0.96, 1.08), vec3(1.07, 1.01, 0.91), canopy);
    if (u_stormParams.x > 0.001) {
        mediump float sWet = clamp(u_stormParams.x, 0.0, 1.0);
        dappleSun = mix(dappleSun, 0.94, sWet);
        dappleTint = mix(dappleTint, vec3(0.95, 0.98, 1.05), sWet);
    }
    if (u_snowParams.x > 0.001) {
        mediump float sCov = clamp(u_snowParams.x, 0.0, 1.0);
        dappleSun = mix(dappleSun, mix(0.90, 1.06, canopy), sCov);
        dappleTint = mix(dappleTint, vec3(0.94, 0.98, 1.05), sCov);
    }

    mediump float sh = sampleTileShadow(v_worldPos);
    mediump float NoL = max(dot(N, u_keyDir), 0.0);
    mediump float NoF = max(dot(N, u_fillDir), 0.0);
    mediump float keyNorm = max(u_keyDir.y, 0.28);
    mediump float sunFactor = (NoL / keyNorm) * mix(1.0 - u_shadowStrength, 1.0, sh) * dappleSun;
    mediump vec3 shadowCool = mix(vec3(0.72, 0.85, 1.22), vec3(1.0), sh);
    mediump vec3 lit = albedo * (u_keyColor * dappleTint * sunFactor * 0.29 + u_skyColor * 0.20 * u_lightMix.x * shadowCool + u_fillColor * NoF * 0.14);

    if (u_pbrFloor != 0) {
        mediump vec3 V = (u_isOrtho != 0) ? normalize(u_viewDir) : normalize(u_cameraPos - v_worldPos);
        mediump vec3 H = normalize(u_keyDir + V);
        mediump float NoH = max(dot(N, H), 0.0);
        mediump float NoV = max(dot(N, V), 0.05);
        mediump float omV = 1.0 - NoV;
        mediump float omV2 = omV * omV;
        mediump float fres = 0.04 + 0.96 * (omV2 * omV2 * omV);
        mediump float ggx = tgDggx(NoH, max(rough * rough, 0.035));
        lit += u_keyColor * (ggx * specBoost * 0.045 * NoL) * sh;
        lit += (u_skyColor * fres * specBoost * 0.08) * u_lightMix.x;
        if (u_stormParams.x > 0.001) {
            mediump float sWet = clamp(u_stormParams.x, 0.0, 1.0);
            mediump float sFlash = clamp(u_stormParams.y, 0.0, 1.0);
            mediump vec3 wetSkyRefl = (u_skyColor * 0.20 + u_keyColor * (0.015 + 0.050 * sFlash)) * (0.28 + 0.72 * fres);
            lit += wetSkyRefl * (mix(0.05, 0.34, stormPuddle) * sWet * (0.55 + 0.45 * sh)) * u_lightMix.x;
        }
        if (u_snowParams.x > 0.001 && snowMask > 0.06) {
            mediump float sCov = clamp(u_snowParams.x, 0.0, 1.0);
            lit += u_skyColor * (fres * snowMask * sCov * 0.075 * (0.45 + 0.55 * sh)) * u_lightMix.x;
        }
    }

)GLSL"
        + R"GLSL(    if (u_glowCount > 0) {
        for (int i = 0; i < 8; ++i) {
            if (i >= u_glowCount) break;
            vec4 glw = u_glows[i];
            float d = length(p - glw.xy) / max(glw.z, 0.25);
            float flick = 0.86 + 0.14 * sin(u_time * 10.5 + float(i) * 2.3);
            vec3 gDir = normalize(vec3(glw.x - p.x, 0.9, glw.y - p.y));
            float gWrap = 0.65 + 0.35 * max(gDir.y, 0.0);
)GLSL"
        + R"GLSL(
            lit += (albedo + vec3(0.05)) * u_glowColors[i] * exp(-d * d * 2.1) * glw.w * flick * gWrap;
        }
    }

    mediump vec3 outCol = applyFlyoverHaze(u_hyperrealism != 0 ? lit * 1.06 * u_lightMix.z : tgToSrgb(tgAces(lit * 1.06 * u_lightMix.z)), v_worldPos);
    if (u_gridAlpha > 0.001) {
        vec2 gridD = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(1e-4));
        float line = 1.0 - clamp(min(gridD.x, gridD.y), 0.0, 1.0);
        vec2 majD = abs(fract(p / 5.0 - 0.5) - 0.5) / max(fwidth(p / 5.0), vec2(1e-4));
        float majLine = 1.0 - clamp(min(majD.x, majD.y), 0.0, 1.0);
        float alpha = clamp(line * u_gridAlpha + majLine * u_gridAlpha * 0.38, 0.0, 0.65);
        outCol = mix(outCol, u_gridColor, alpha);
    }

    fragColor = vec4(applyFog3State(outCol, fogSt), 1.0);
#else
)GLSL"
        + R"GLSL(
    vec2 fogSt = sampleFogState(p);
    if (u_fogEnabled != 0 && fogSt.x < 0.005) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    // The gorge is cut geometrically. Its underlying map tiles must not
    // change the sand, photo normals or roughness at a mesa edge.
    vec4 m0 = u_hasSimElev == 2 ? vec4(0.0, 1.0, 0.0, 0.0) : sampleMaskRaw(p);
    float waterW = m0.a;
#if !defined(TERRAIN_HYPER_NODISCARD)
#if !defined(ANTS_WEBGL)
    if (u_hyperrealism == 0)
#endif
    if (waterW > 0.50) discard;
#endif

    float fw = max(length(fwidth(p)), 1e-4);
    float aaFine = 1.0 - smoothstep(0.025, 0.095, fw);
    float aaPeb = 1.0 - smoothstep(0.040, 0.140, fw);
    float aaSpark = 1.0 - smoothstep(0.008, 0.030, fw);

    vec3 V = (u_isOrtho != 0) ? normalize(u_viewDir) : normalize(u_cameraPos - v_worldPos);
    float sh = sampleTileShadow(v_worldPos);
    vec3 albedo = vec3(0.25);
    vec3 N = vec3(0.0, 1.0, 0.0);
    float rough = 0.84;
    float specBoost = 0.04;

    vec2 cell = floor(p);
    vec2 localUv = fract(p);
    vec4 mapSample = texture(u_mapTex, (cell + 0.5) / u_mapSize);
    float rawIdx = floor(mapSample.r * 255.0 + 0.5);
    float scorchFlag = mapSample.g;
    float aCol = mod(rawIdx, u_atlasGrid.x);
    float aRow = floor(rawIdx / u_atlasGrid.x);

    float mudSheen = 0.0;
    float wS = 0.0;
    float stormPuddle = 0.0;
    float stormPuddleRing = 0.0;
    float snowMask = 0.0;
    float pomShadow = 1.0;
    vec3 hyperWetEnvSpec = vec3(0.0);
#if !defined(ANTS_WEBGL)
)GLSL"
        + R"GLSL(
    float hAboveWater = v_worldPos.y - u_waterY;
    float depth = max(0.0, -hAboveWater);
    float pores = 0.0, paving = 0.0;
    if (u_hyperrealism != 0) {
        pores = tgNoise(p*5.6)*0.60 + tgNoise(p*18.2)*0.40;
        paving = smoothstep(0.28, 0.72, m0.b + (pores - 0.5) * 0.10);
    }
#endif
    if (u_pbrFloor != 0) {
        float wM0 = m0.r, wS0 = m0.g, wL0 = m0.b;
        float wG0 = max(0.0, 1.0 - wM0 - wS0 - wL0 - waterW);
        float wSum0 = max(wG0 + wM0 + wS0 + wL0, 1e-4);
        wG0 /= wSum0; wM0 /= wSum0; wS0 /= wSum0; wL0 /= wSum0;
        float maxRaw = max(max(wG0, wM0), max(wS0, wL0));
        float wG = wG0, wM = wM0, wL = wL0;
        wS = wS0;
#if defined(TERRAIN_HYPER_PHOTO_FAST)
        N = normalize(v_geoNormal);
        if (u_stormParams.x > 0.001) {
            float sWet = clamp(u_stormParams.x, 0.0, 1.0);
            float pField = tgNoise(p * 0.62 + vec2(3.7, 8.9)) * 0.62 + tgNoise(p * 1.52 + vec2(14.1, 2.3)) * 0.38;
            float flatMask = (1.0 - wL0 * 0.82) * (1.0 - smoothstep(0.30, 0.52, waterW)) * (1.0 - clamp(scorchFlag, 0.0, 1.0));
            stormPuddle = smoothstep(0.60, 0.74, pField) * flatMask * sWet;
            if (stormPuddle > 0.04 && u_stormParams.w > 0.001) {
                stormPuddleRing = tgRainRipples(p * 1.24, u_stormParams.z, stormPuddle * u_stormParams.w).z;
            }
        }
#else
#if !defined(ANTS_WEBGL)
        bool hyperPhotoFast = (u_hyperrealism != 0 && u_hasPhotoTex != 0 && u_snowParams.x <= 0.001);
#else
        bool hyperPhotoFast = false;
#endif
        if (!hyperPhotoFast) {
        float broad = tgNoise(p * 0.14 + vec2(5.3, 2.7));
        float patchTone = tgNoise(p * 0.31 + vec2(13.1, 8.4));
        float macro = tgNoise(p * 0.44) * 0.68 + tgNoise(p * 0.96 + vec2(7.1, 3.9)) * 0.32;
        float med = tgNoise(p * 2.65 + vec2(2.3, 9.7));
        float fine = mix(0.5, tgNoise(p * 14.5), aaFine);

        vec3 colDirt = vec3(0.0), colMud = vec3(0.0), colSand = vec3(0.0), colSlate = vec3(0.0);
        float mudWet = 0.0, mudMicro = 0.5, mudFlow0 = 0.5, crack = 0.0, dune = 0.5;
        float slateFiss = 0.0, slateH = 0.5;
        vec4 gCoarse = vec4(0.0);
        vec4 gFine = vec4(0.0);
        float stoneHeight = 0.0, stoneMask = 0.0;
#if defined(ANTS_WEBGL)
        vec4 slateLut = vec4(0.0, 0.5, 0.5, 0.0);
        if (u_quality >= 1 && (wG0 > 0.005 || wL0 > 0.001) && aaPeb > 0.005) {
            slateLut = texture(u_detailLut, vec3(p * 0.13, 1.0));
            crack = slateLut.a * aaPeb;
        }
        if (u_quality >= 1 && (wG0 > 0.005 || wS0 > 0.005)) {
            float gZone = smoothstep(0.24, 0.78, broad * 0.55 + patchTone * 0.45);
)GLSL"
        + R"GLSL(
            if (aaPeb > 0.005) gCoarse = tgGravelLayer(p * 5.2, mix(0.28, 0.76, gZone));
)GLSL"
        + R"GLSL(            stoneHeight = gCoarse.y * aaPeb * 0.28;
            stoneMask = clamp(gCoarse.x * aaPeb * 0.88, 0.0, 1.0);
        }
#else
        if (u_quality >= 1 && (wG0 > 0.005 || wL0 > 0.005) && aaPeb > 0.005) {
            crack = pow(clamp(1.0 - abs(2.0 * tgNoise(p * 4.4 + vec2(med * 1.15, -macro * 0.8)) - 1.0), 0.0, 1.0), 7.5) * aaPeb;
        }
        if (u_quality >= 1 && (wG0 > 0.005 || wS0 > 0.005)) {
            float gZone = smoothstep(0.24, 0.78, broad * 0.55 + patchTone * 0.45);
            if (aaPeb > 0.005) gCoarse = tgGravelLayer(p * 5.2, mix(0.28, 0.76, gZone));
            if (u_quality >= 2 && aaFine > 0.005) gFine = tgGravelLayer(p * 11.4 + vec2(7.3, 11.9), mix(0.38, 0.84, gZone));
            stoneHeight = gCoarse.y * aaPeb * 0.22 + gFine.y * aaFine * 0.10;
            stoneMask = clamp(gCoarse.x * aaPeb * 0.78 + gFine.x * aaFine * 0.36, 0.0, 1.0);
        }
#endif

        // Per-screen-pixel height-modulated organic biome blending on transition pixels (eliminates stair-stepping)
        if (maxRaw < 0.994) {
            float edgeGrain = tgNoise(p * 7.2 + vec2(3.7, 9.1));
            float pebLift = gCoarse.x * gCoarse.y * aaPeb;
            float hG = (med - 0.5) * 0.16 + (edgeGrain - 0.5) * 0.12 + (fine - 0.5) * 0.06;
            float hM = (0.5 - med) * 0.14 + (edgeGrain - 0.5) * 0.09 - pebLift * 0.14;
            float hS = (med - 0.5) * 0.16 + (edgeGrain - 0.5) * 0.13 + (fine - 0.5) * 0.07 + pebLift * 0.24;
            float hL = (edgeGrain - 0.5) * 0.08 + (fine - 0.5) * 0.05;
            float sG = wG0 > 0.001 ? wG0 + 4.0 * wG0 * (1.0 - wG0) * hG : 0.0;
            float sM = wM0 > 0.001 ? wM0 + 4.0 * wM0 * (1.0 - wM0) * hM : 0.0;
            float sS = wS0 > 0.001 ? wS0 + 4.0 * wS0 * (1.0 - wS0) * hS : 0.0;
            float sL = wL0 > 0.001 ? wL0 + 4.0 * wL0 * (1.0 - wL0) * hL : 0.0;
            float topS = max(max(sG, sM), max(sS, sL));
            float band = clamp(fw * 0.72 + 0.068, 0.068, 0.16);
            float kG = max(sG - (topS - band), 0.0);
            float kM = max(sM - (topS - band), 0.0);
            float kS = max(sS - (topS - band), 0.0);
            float kL = max(sL - (topS - band), 0.0);
            kG *= kG; kM *= kM; kS *= kS; kL *= kL;
            float kSum = max(kG + kM + kS + kL, 1e-5);
            wG = kG / kSum; wM = kM / kSum; wS = kS / kSum; wL = kL / kSum;
        }
        if (wG > 0.005) {
            float mottle = macro * 0.55 + med * 0.45;
            float mulch = smoothstep(0.76, 0.91, fine) * aaFine;
            float edgeDist = min(min(p.x, u_mapSize.x - p.x), min(p.y, u_mapSize.y - p.y));
            float edgeMoss = smoothstep(3.8, 0.0, edgeDist) * smoothstep(0.42, 0.78, macro * 0.6 + med * 0.4);
            colDirt = mix(vec3(0.185, 0.130, 0.095), vec3(0.342, 0.248, 0.182), clamp(macro * 0.52 + med * 0.28 + broad * 0.20, 0.0, 1.0));
            colDirt = mix(colDirt, vec3(0.260, 0.240, 0.222), smoothstep(0.38, 0.78, patchTone) * 0.44);
            colDirt = mix(colDirt, vec3(0.405, 0.316, 0.236), smoothstep(0.56, 0.88, broad * 0.65 + mottle * 0.35) * 0.36);
            colDirt *= (0.91 + 0.16 * mottle);
            vec3 cCol = tgGravelColor(gCoarse.z) * (0.86 + 0.24 * gCoarse.y);
            vec3 fCol = mix(tgGravelColor(gFine.z), colDirt, 0.30) * (0.88 + 0.20 * gFine.y);
            colDirt *= (1.0 - gCoarse.w * aaPeb * 0.10 - gFine.w * aaFine * 0.06);
            colDirt = mix(colDirt, fCol, gFine.x * aaFine * 0.16);
            colDirt = mix(colDirt, cCol, gCoarse.x * aaPeb * 0.28);
            colDirt = mix(colDirt, vec3(0.135, 0.095, 0.070), mulch * 0.13 + crack * 0.13);
            colDirt = mix(colDirt, vec3(0.105, 0.195, 0.055), edgeMoss * 0.28) * (0.95 + 0.10 * fine);
        }
)GLSL"
        + R"GLSL(        if (wM > 0.005) {
            vec2 mR1 = mat2(0.84, 0.54, -0.54, 0.84) * p, mR2 = mat2(0.56, -0.83, 0.83, 0.56) * p;
            float slosh = u_time * 0.12;
            float mudVar = (tgNoise(mR1 * 0.62 + vec2(2.3, 5.1)) - 0.5) * 0.18 +
                           (tgNoise(mR2 * 1.38 + vec2(7.1, 3.4)) - 0.5) * 0.08;
            float mudDensity = wM0;
            float noWat = 1.0 - smoothstep(0.08, 0.56, waterW) * 0.65;
            if (u_quality >= 1) {
                if (u_quality == 1) {
                    float r1 = 0.86;
                    vec4 ma = sampleMaskRaw(p + vec2(r1, r1)), mb = sampleMaskRaw(p + vec2(-r1, r1));
                    vec4 mc = sampleMaskRaw(p + vec2(r1, -r1)), md = sampleMaskRaw(p + vec2(-r1, -r1));
                    float avgM = 0.25 * (ma.r + mb.r + mc.r + md.r);
                    float avgW = 0.25 * (ma.a + mb.a + mc.a + md.a);
                    mudDensity = wM0 * 0.30 + avgM * 0.70;
                    noWat = 1.0 - smoothstep(0.08, 0.56, max(waterW, avgW)) * 0.65;
                } else {
                    vec4 m1a = sampleMaskRaw(p + vec2(0.66, 0.0)),  m1b = sampleMaskRaw(p + vec2(-0.66, 0.0));
                    vec4 m1c = sampleMaskRaw(p + vec2(0.0, 0.66)),  m1d = sampleMaskRaw(p + vec2(0.0, -0.66));
                    float avg1 = 0.25 * (m1a.r + m1b.r + m1c.r + m1d.r);
                    float avgW1 = 0.25 * (m1a.a + m1b.a + m1c.a + m1d.a);
                    vec4 m2a = sampleMaskRaw(p + vec2(1.04, 1.04)),  m2b = sampleMaskRaw(p + vec2(-1.04, 1.04));
                    vec4 m2c = sampleMaskRaw(p + vec2(1.04, -1.04)), m2d = sampleMaskRaw(p + vec2(-1.04, -1.04));
                    float avg2 = 0.25 * (m2a.r + m2b.r + m2c.r + m2d.r);
                    float avg3 = 0.25 * (
                        sampleMaskRaw(p + vec2(1.82, 0.0)).r + sampleMaskRaw(p + vec2(-1.82, 0.0)).r +
                        sampleMaskRaw(p + vec2(0.0, 1.82)).r + sampleMaskRaw(p + vec2(0.0, -1.82)).r);
                    mudDensity = wM0 * 0.14 + avg1 * 0.24 + avg2 * 0.30 + avg3 * 0.32;
)GLSL"
        + R"GLSL(
                    noWat = 1.0 - smoothstep(0.08, 0.56, max(waterW, avgW1)) * 0.65;
                }
            }
            float deepCore = smoothstep(0.14, 0.98, mudDensity + mudVar) * noWat;
            mudFlow0 = tgNoise(mR1 * vec2(1.45, 1.95) + vec2(broad * 0.55 + slosh, macro * 0.45 - slosh * 0.6 + 2.4));
            float flowB = tgNoise(mR2 * vec2(1.85, 2.35) + vec2(-mudFlow0 * 0.75 - slosh * 0.5, broad * 0.42 + 5.1));
            float ooze = mudFlow0 * 0.54 + flowB * 0.46;
            float siltFine = (aaFine > 0.01) ? mix(0.5, fine * 0.48 + tgNoise(mR2 * 19.0 + vec2(mudFlow0 * 0.4, 3.1)) * 0.52, aaFine) : 0.5;
            float wetCurve = pow(deepCore, 1.15);
            float sheenCurve = pow(deepCore, 1.38);
            mudWet = clamp(mix(0.16, 0.84, wetCurve) * (0.78 + 0.22 * ooze), 0.0, 1.0);
            mudMicro = mix(siltFine * 0.78 + ooze * 0.22, siltFine * 0.42 + ooze * 0.58, wetCurve);
            mudSheen = wM * clamp(mix(0.06, 0.78, sheenCurve) * (0.70 + 0.30 * ooze), 0.0, 1.0);
            vec3 bankCol = mix(vec3(0.080, 0.075, 0.069), vec3(0.102, 0.095, 0.086), clamp(broad * 0.26 + ooze * 0.74, 0.0, 1.0)) * (0.93 + 0.14 * siltFine);
            vec3 midMudCol = mix(vec3(0.055, 0.053, 0.051), vec3(0.070, 0.067, 0.064), clamp(ooze * 0.72 + broad * 0.28, 0.0, 1.0)) * (0.94 + 0.12 * siltFine);
            vec3 poolCol = mix(vec3(0.034, 0.034, 0.035), vec3(0.046, 0.046, 0.047), clamp(ooze * 0.70 + broad * 0.30, 0.0, 1.0)) * (0.95 + 0.10 * siltFine);
            float deepMid = smoothstep(0.04, 0.68, deepCore);
            float deepRich = pow(smoothstep(0.28, 1.00, deepCore), 1.25);
            colMud = mix(mix(bankCol, midMudCol, deepMid), poolCol, deepRich);
        }
        if (wS > 0.005) {
)GLSL"
        + R"GLSL(            dune = 0.5 + 0.5 * sin(p.x * 4.6 + p.y * 2.9 + macro * 4.2 + broad * 2.8);
            float sMulch = smoothstep(0.76, 0.91, fine) * aaFine;
            vec3 sandWarm = mix(vec3(0.52, 0.46, 0.39), vec3(0.73, 0.66, 0.57), dune * 0.34 + macro * 0.42 + broad * 0.24);
            colSand = mix(sandWarm, vec3(0.56, 0.53, 0.49), smoothstep(0.42, 0.80, patchTone) * 0.35) * (0.94 + 0.12 * fine);
            colSand *= (1.0 - gCoarse.w * aaPeb * 0.08);
            colSand = mix(colSand, mix(tgGravelColor(gFine.z), vec3(0.66, 0.62, 0.56), 0.45), gFine.x * aaFine * 0.14);
            colSand = mix(colSand, mix(tgGravelColor(gCoarse.z), vec3(0.68, 0.64, 0.58), 0.38), gCoarse.x * aaPeb * 0.20);
            colSand = mix(colSand, vec3(0.41, 0.36, 0.30), sMulch * 0.15);
        }
#if !defined(ANTS_WEBGL)
        if (u_hyperrealism != 0) wL = wL0;
        else
#endif
        if (wL > 0.005) {
            colSlate = mix(vec3(0.19, 0.20, 0.29), vec3(0.34, 0.35, 0.45), med * 0.65 + fine * 0.35);
            if (u_quality >= 1 && aaPeb > 0.01) {
#if defined(ANTS_WEBGL)
                vec3 sl = slateLut.rgb;
#else
                vec3 sl = tgSlateSurface(p);
#endif
                slateFiss = sl.x * aaPeb;
                slateH = sl.z;
                colSlate *= (0.91 + 0.16 * sl.y) * (0.95 + 0.10 * sl.z);
                colSlate = mix(colSlate, colSlate * vec3(0.56, 0.58, 0.64), slateFiss * 0.68);
            }
            colSlate = mix(colSlate, vec3(0.11, 0.12, 0.17), crack * 0.22);
            colSlate = mix(colSlate, vec3(0.12, 0.20, 0.09), max(slateFiss * 0.50, crack) * smoothstep(0.50, 0.84, macro) * 0.26);
        }

        albedo = colDirt * wG + colMud * wM + colSand * wS + colSlate * wL;
)GLSL"
        + R"GLSL(
        rough = wG * mix(0.89, 0.66, stoneMask * 0.60) + wM * mix(0.74, 0.34, mudWet) +
                wS * mix(0.83, 0.68, stoneMask * 0.45) + wL * mix(0.58, 0.88, slateFiss * 0.75);
        specBoost = wG * mix(0.020, 0.052, stoneMask * 0.55) + wM * mix(0.038, 0.145, mudWet) +
                    wS * mix(0.036, 0.056, stoneMask * 0.45) + wL * mix(0.080, 0.028, slateFiss * 0.75);

        // Natural wet shoreline darkening & glossy damp bank right where soil/sand/mud meets water
#if !defined(ANTS_WEBGL)
        if (u_hyperrealism == 0)
#endif
        {
            float wetNoise = (macro * 0.60 + med * 0.40 - 0.5) * 0.07;
            float wetBank = smoothstep(0.005, 0.32, waterW + wetNoise);
            float wetGloss = smoothstep(0.07, 0.40, waterW + wetNoise * 0.5);
            albedo *= mix(1.0, 0.72, wetBank);
            rough = mix(rough, min(rough, 0.30), wetGloss);
            specBoost = mix(specBoost, max(specBoost, 0.14), wetGloss);
        }

        // Only sample neighboring mask heights near biome transitions (skips 2 fetches on ~80% of land pixels!)
        float gradX = 0.0;
        float gradZ = 0.0;
        if (maxRaw < 0.992 || waterW > 0.005) {
            float eps = 0.055;
            float hC = pbrMaskHeight(m0);
            gradX = (hC - pbrMaskHeight(sampleMaskRaw(p + vec2(eps, 0.0)))) * 1.65;
            gradZ = (hC - pbrMaskHeight(sampleMaskRaw(p + vec2(0.0, eps)))) * 1.65;
        }
        float microH = (wG * (fine * 0.10 + stoneHeight * 0.40) + wM * (mudMicro * 0.10 - 0.10) +
                        wS * (dune * 0.07 + stoneHeight * 0.30 + 0.10) + wL * (fine * 0.08 + slateH * 0.42 + 0.10));
        vec2 dpx = dFdx(p), dpy = dFdy(p);
        float det = dpx.x * dpy.y - dpx.y * dpy.x;
        float dHx = dFdx(microH), dHy = dFdy(microH);
        vec2 microGrad = abs(det) > 1e-6
            ? clamp(vec2(dpy.y * dHx - dpx.y * dHy, -dpy.x * dHx + dpx.x * dHy) / det * (0.085 * aaPeb), vec2(-0.34), vec2(0.34))
            : vec2(0.0);
        vec3 baseGeoN = normalize(v_geoNormal);
        N = normalize(vec3(baseGeoN.x + gradX - microGrad.x, baseGeoN.y, baseGeoN.z + gradZ - microGrad.y));
        if (u_quality >= 2 && wM > 0.01) {
            float eM = 0.08, slosh = u_time * 0.12, wAmp = 0.32 * (0.45 + 0.55 * mudWet);
            mat2 mRot = mat2(0.84, 0.54, -0.54, 0.84);
)GLSL"
        + R"GLSL(            vec2 mSc = vec2(1.45, 1.95), mWarp = vec2(broad * 0.55 + slosh, macro * 0.45 - slosh * 0.6 + 2.4);
            float mXh = tgNoise((mRot * (p + vec2(eM, 0.0))) * mSc + mWarp), mZh = tgNoise((mRot * (p + vec2(0.0, eM))) * mSc + mWarp);
            N = normalize(N + vec3((mudFlow0 - mXh) * wAmp, 0.0, (mudFlow0 - mZh) * wAmp) * wM);
        }
        float slope = clamp(length(N.xz), 0.0, 1.0);
        float ledgeFace = smoothstep(0.08, 0.45, wL0) * (1.0 - smoothstep(0.56, 0.92, wL0));
        float ledgeBaseAo = smoothstep(0.01, 0.16, wL0) * (1.0 - smoothstep(0.22, 0.50, wL0));
        float mudEdge = smoothstep(0.02, 0.30, wM0) * (1.0 - smoothstep(0.42, 0.82, wM0)) * (1.0 - smoothstep(0.16, 0.48, waterW));
        float mudDamp = smoothstep(0.05, 0.52, wM0) * (1.0 - wM) * (1.0 - wL) * (1.0 - smoothstep(0.16, 0.48, waterW));
        albedo = mix(albedo * (1.0 - slope * 0.15 - ledgeBaseAo * 0.24 - mudEdge * 0.05 - mudDamp * 0.16), vec3(0.068, 0.064, 0.060), mudEdge * 0.08);
        rough = mix(rough, min(rough, 0.58), max(mudEdge * 0.20, mudDamp * 0.45));
        specBoost = mix(specBoost, max(specBoost, 0.062), max(mudEdge * 0.20, mudDamp * 0.45));
#if !defined(ANTS_WEBGL)
        if (u_hyperrealism == 0)
#endif
        albedo = mix(albedo, vec3(0.145, 0.152, 0.215), ledgeFace * 0.38);

        if (((rawIdx > 8.5 && rawIdx < 12.5) || (rawIdx > 228.5 && rawIdx < 238.5)) && wM > 0.30) {
            float h1 = tgHash(cell + vec2(rawIdx * 0.13, 1.7));
            float h2 = tgHash(cell + vec2(3.1, rawIdx * 0.19));
            vec4 bub;
            if (abs(rawIdx - 11.0) < 0.5 || (rawIdx > 228.5 && rawIdx < 233.5)) {
                float per = 2.6 + h1 * 1.7;
                vec4 b1 = tgMudBubble(localUv, vec2(0.70 + (h1 - 0.5) * 0.10, 0.72 + (h2 - 0.5) * 0.10), 0.118, per, h2, u_time);
                vec4 b2 = tgMudBubble(localUv, vec2(0.26 + (h2 - 0.5) * 0.10, 0.26 + (h1 - 0.5) * 0.10), 0.095, per, fract(h2 + 0.43), u_time);
                bub = vec4(b1.xy + b2.xy, max(b1.z, b2.z), clamp(b1.w + b2.w, -0.25, 0.85));
            } else {
                bool lg = rawIdx > 9.5;
                bub = tgMudBubble(localUv, vec2(0.49 + (h1 - 0.5) * 0.16, 0.50 + (h2 - 0.5) * 0.16), lg ? 0.155 : 0.125, (lg ? 2.8 : 2.3) + h1 * 1.8, h2, u_time);
            }
            N = normalize(N + vec3(bub.x, 0.0, bub.y) * (0.38 * wM));
            albedo *= mix(1.0, clamp(1.0 - bub.w * 0.16, 0.84, 1.06), wM);
            albedo = mix(albedo, colMud * vec3(1.26, 1.26, 1.27) + vec3(0.006, 0.006, 0.006), max(0.0, -bub.w) * 0.42 * wM);
            rough = mix(rough, 0.22, bub.z * wM);
            specBoost = mix(specBoost, 0.22, bub.z * wM);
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

)GLSL"
        + R"GLSL(        // Fire-wall scorch bed darkening + glowing ash seam beneath active fire walls
#if !defined(ANTS_WEBGL)
        if (u_hyperrealism == 0)
#endif
        if (scorchFlag > 0.5) {
            float dCtr = length(localUv - vec2(0.5));
            float scorch = smoothstep(0.62, 0.18, dCtr);
            albedo = mix(albedo, vec3(0.025, 0.018, 0.014), scorch * 0.82);
            rough = mix(rough, 0.92, scorch);
        }

        // Rain Storm wetness: damp earth darkening, organic dark wet puddles (using tgNoise LUT), and puddle splashes
        if (u_stormParams.x > 0.001) {
            float sWet = clamp(u_stormParams.x, 0.0, 1.0);
            float pField = tgNoise(p * 0.62 + vec2(3.7, 8.9)) * 0.62 + tgNoise(p * 1.52 + vec2(14.1, 2.3)) * 0.38;
            float flatMask = (1.0 - wL0 * 0.82) * (1.0 - smoothstep(0.30, 0.52, waterW)) * (1.0 - clamp(scorchFlag, 0.0, 1.0));
            stormPuddle = smoothstep(0.60, 0.74, pField) * flatMask * sWet;
            albedo *= mix(1.0, 0.68, sWet * (1.0 - wM * 0.35));
            albedo = mix(albedo, albedo * vec3(0.44, 0.50, 0.60), stormPuddle);
)GLSL"
        + R"GLSL(
            rough = mix(rough, max(0.26, rough * 0.58), sWet);
            rough = mix(rough, 0.12, stormPuddle);
            specBoost = mix(specBoost, max(specBoost * 1.55, 0.12), sWet);
            specBoost = mix(specBoost, 0.32, stormPuddle);
            N = normalize(mix(N, vec3(0.0, 1.0, 0.0), stormPuddle * 0.88));
            if (stormPuddle > 0.04 && u_stormParams.w > 0.001) {
                vec3 pRip = tgRainRipples(p * 1.24, u_stormParams.z, stormPuddle * u_stormParams.w);
                N = normalize(N + vec3(pRip.x, 0.0, pRip.y) * 0.28);
                stormPuddleRing = pRip.z;
            }
        }

        // Snow Storm: natural powdery white-blue frost & drifted snow patches preserving dark mud & water readability
        if (u_snowParams.x > 0.001) {
            float sCov = clamp(u_snowParams.x, 0.0, 1.0);
            vec2 sp = mat2(0.86, 0.51, -0.51, 0.86) * p;
            float driftBroad = tgNoise(sp * vec2(0.24, 0.38) + vec2(4.2, 11.7));
            float driftMed = tgNoise(sp * vec2(0.78, 1.15) + vec2(driftBroad * 1.1, 6.3));
            float driftFine = tgNoise(p * 3.4 + vec2(driftMed * 0.8, 2.9));
            float driftField = driftBroad * 0.52 + driftMed * 0.34 + driftFine * 0.14;

            float snowDirt = smoothstep(0.18, 0.72, driftField + 0.16) * 0.88;
            float snowSand = smoothstep(0.28, 0.78, driftField + 0.08 - (dune - 0.5) * 0.18) * 0.68;
            float snowMudBank = (1.0 - smoothstep(0.20, 0.70, mudWet)) * smoothstep(0.36, 0.80, driftField) * 0.34;
            float snowSlate = (smoothstep(0.32, 0.76, driftField) * 0.54 + max(slateFiss, crack) * 0.42) * (1.0 - ledgeFace * 0.82);
            float baseSnow = snowDirt * wG + snowSand * wS + snowMudBank * wM + snowSlate * wL;

            float iceShore = smoothstep(0.12, 0.46, waterW) * smoothstep(0.26, 0.70, driftMed * 0.6 + driftFine * 0.4) * (1.0 - wM * 0.65);
            float fireMelt = (scorchFlag > 0.5) ? smoothstep(0.68, 0.22, length(localUv - vec2(0.5))) : 0.0;
            snowMask = clamp(max(baseSnow, iceShore * 0.84) * (1.0 - fireMelt) * sCov, 0.0, 0.94);

)GLSL"
        + R"GLSL(            vec3 snowCol = mix(vec3(0.52, 0.64, 0.82), vec3(0.84, 0.90, 0.97),
                               clamp(driftBroad * 0.55 + driftMed * 0.30 + driftFine * 0.15, 0.0, 1.0));
            snowCol = mix(snowCol, vec3(0.70, 0.84, 0.96), iceShore * 0.55);
            albedo = mix(albedo, snowCol, snowMask);
            rough = mix(rough, mix(0.68, 0.28, iceShore * 0.75), snowMask);
            specBoost = mix(specBoost, mix(0.10, 0.24, iceShore * 0.75), snowMask);
            vec3 driftN = normalize(vec3((driftMed - 0.5) * 0.20 + (driftBroad - 0.5) * 0.12, 1.0,
                                         (driftFine - 0.5) * 0.14 - (driftMed - 0.5) * 0.14));
            N = normalize(mix(N, driftN, snowMask * 0.62));
        }
        } else {
            N = normalize(v_geoNormal);
            if (u_stormParams.x > 0.001) {
                float sWet = clamp(u_stormParams.x, 0.0, 1.0);
                float pField = tgNoise(p * 0.62 + vec2(3.7, 8.9)) * 0.62 + tgNoise(p * 1.52 + vec2(14.1, 2.3)) * 0.38;
                float flatMask = (1.0 - wL0 * 0.82) * (1.0 - smoothstep(0.30, 0.52, waterW)) * (1.0 - clamp(scorchFlag, 0.0, 1.0));
                stormPuddle = smoothstep(0.60, 0.74, pField) * flatMask * sWet;
                if (stormPuddle > 0.04 && u_stormParams.w > 0.001) {
                    stormPuddleRing = tgRainRipples(p * 1.24, u_stormParams.z, stormPuddle * u_stormParams.w).z;
                }
            }
        }
#endif
        if (u_hyperrealism != 0) {
#if !defined(ANTS_WEBGL)
        paving *= 1.0-snowMask;
        if (u_hasPhotoTex != 0) {
            // Fully opaque, grit-free paving replaces all soil material channels.
            if (depth <= 0.12 && !(paving == 1.0 && m0.b >= 0.94 && m0.r == 0.0)) {
            // Inigo Quilez 3-tap Hex Stochastic Texture Bombing on 2K Poly Haven dirt + smooth glossy wet mud!
)GLSL"
        + R"GLSL(
            float bSum = max(wS + wM + wG, 1e-4);
            float pS = wS / bSum;
            float pM = wM / bSum;
            float pG = wG / bSum;
            float pDry = pS + pG;

            // Compute mud mask FIRST so dry-only pixels (~75% of map) skip mud hex-bombing & warp/finger noise!
            const vec2 soak = vec2(0.14, 0.113);
            const vec2 across = vec2(-soak.y, soak.x);
            float mTight = u_hasSimElev == 2 ? 0.0 : 0.25 * (
                sampleMaskRaw(p + soak).r + sampleMaskRaw(p - soak).r +
                sampleMaskRaw(p + across).r + sampleMaskRaw(p - across).r);
            // Carry the bank material under the shallows until silt takes over.
            float mudField = max(0.70*wM0+0.30*mTight,
                                 smoothstep(0.12,0.64,waterW));
            bool needMudPhoto = (mudField > 0.09 || mTight > 0.015);
            vec2 warp = vec2(0.0);
            float mudFinger = pores;
            if (needMudPhoto) {
                warp = vec2(tgNoise(p * 1.35 + vec2(2.1, 5.7)), tgNoise(p * 1.35 + vec2(9.3, 1.4))) - vec2(0.5);
                mudFinger = tgNoise(p * 1.75 + warp * 1.15) * 0.52
                          + tgNoise(p * 4.60 - warp * 0.65) * 0.32
                          + tgNoise(p * 11.8 + vec2(3.1, 7.2)) * 0.16;
            }

            // Skip dry-soil parallax and its shadow ray under stone, deep mud, and submerged silt.
            vec3 Vpom = normalize(u_isOrtho != 0 ? u_viewDir : (u_cameraPos - v_worldPos));
            vec2 dryUv = p * 0.25;
            vec2 mudUv = p * 0.19;
            float pomDepthScale = 0.068 * pDry * clamp(aaPeb * 1.15, 0.25, 1.0);
            float pomHitH = 0.5;
            if (u_isOrtho == 0) {
                float h = textureLod(u_photoRhArr,vec3(dryUv,0.0),2.5).g;
                dryUv -= Vpom.xz*pomDepthScale*(0.5-h);
            } else if (pDry > 0.05 && paving < 0.92 && depth < 0.04 && mudField < 0.85) {
                vec2 pDir = (Vpom.xz / max(Vpom.y, 0.42)) * pomDepthScale;
                const int kPomSteps = 5;
                float layerD = 1.0 / float(kPomSteps);
                float curLayer = 0.0;
                vec2 dUv = pDir * layerD;
                vec2 curUv = dryUv;
                // Issue the independent ray samples together. Select the first
                // intersection in depth order without divergent texture fetches.
                vec2 uv1 = curUv - dUv, uv2 = uv1 - dUv, uv3 = uv2 - dUv;
                vec2 uv4 = uv3 - dUv, uv5 = uv4 - dUv;
                float h0 = texture(u_photoRhArr, vec3(curUv, 0.0)).g;
                float h1 = texture(u_photoRhArr, vec3(uv1, 0.0)).g;
                float h2 = texture(u_photoRhArr, vec3(uv2, 0.0)).g;
                float h3 = texture(u_photoRhArr, vec3(uv3, 0.0)).g;
                float h4 = texture(u_photoRhArr, vec3(uv4, 0.0)).g;
                float h5 = texture(u_photoRhArr, vec3(uv5, 0.0)).g;
                float curH = h0, prevH = h0;
                if (curLayer < 1.0 - curH) { prevH = curH; curH = h1; curLayer += layerD; curUv = uv1; }
                if (curLayer < 1.0 - curH) { prevH = curH; curH = h2; curLayer += layerD; curUv = uv2; }
                if (curLayer < 1.0 - curH) { prevH = curH; curH = h3; curLayer += layerD; curUv = uv3; }
                if (curLayer < 1.0 - curH) { prevH = curH; curH = h4; curLayer += layerD; curUv = uv4; }
                if (curLayer < 1.0 - curH) { prevH = curH; curH = h5; curLayer += layerD; curUv = uv5; }
)GLSL"
        + R"GLSL(
                vec2 prevUv = curUv + dUv;
                float afterD = (1.0 - curH) - curLayer;
                float beforeD = (1.0 - prevH) - (curLayer - layerD);
                float pomW = clamp(afterD / min(afterD - beforeD, -1e-4), 0.0, 1.0);
                dryUv = mix(curUv, prevUv, pomW);
                pomHitH = mix(curH, prevH, pomW);

                // 3-step directional POM self-shadowing (skipped completely when already in cast shadow!).
                if (sh > 0.04) {
                    vec2 lDir = (u_keyDir.xz / max(u_keyDir.y, 0.30)) * pomDepthScale * 1.15;
                    float selfOcc = 0.0;
                    for (int si = 1; si <= 3; ++si) {
                        float sf = float(si) / 3.0;
                        float shH = texture(u_photoRhArr, vec3(dryUv + lDir * sf, 0.0)).g;
                        float blocker = (shH - pomHitH) - sf * 0.44;
                        selfOcc = max(selfOcc, blocker * (1.35 - 0.55 * sf));
                    }
                    pomShadow = clamp(1.0 - clamp(selfOcc * 2.15, 0.0, 0.58) * pDry, 0.42, 1.0);
                }
            }

            // 3-tap Hex Stochastic Texture Bombing eliminates 100% of grid/tiling repetition!
)GLSL"
        + R"GLSL(
            vec3 albS, nrmS, rhS;
            tgHexBombPhoto(dryUv, 0.0, albS, nrmS, rhS);
            vec3 soilTone;
            vec3 drySoil = gardenSoil(p, albS, rhS.g, soilTone);
            // The photo path shares a mineral plate. Retain the pale sand
            // footprint, using the existing pores to break up its edge.
            float sand = smoothstep(0.32, 0.68, wS0 + (pores - 0.5) * 0.18);
            drySoil = mix(drySoil, drySoil * vec3(1.34,1.29,1.18) + vec3(0.12,0.10,0.075), sand);

            vec3 albM = albS, nrmM = nrmS, rhM = rhS;
            vec3 wetMudCol = vec3(0.0);
            float mudTrough = 0.0;
            float pMsoft = 0.0;
            float dampSoak = 0.0;
            if (needMudPhoto) {
                tgHexBombPhoto(mudUv * 1.45, 1.0, albM, nrmM, rhM);
                mudTrough = clamp(rhM.b, 0.0, 1.0);
                float mudDetail = tgNoise(p * 4.5 + vec2(6.1, 2.3)) * 0.55 + tgNoise(p * 11.2 + vec2(1.9, 9.4)) * 0.45;
                vec3 wetRealSoil = albS * vec3(0.52, 0.43, 0.33) * soilTone;
                vec3 wetHumus = albM * vec3(1.12, 0.94, 0.76) * soilTone;
                wetMudCol = mix(wetHumus, wetRealSoil, 0.56) * mix(1.06, 0.64, mudTrough) * (0.84 + 0.32 * mudDetail);
                float heightBias = (rhM.g - rhS.g) * 0.14 + (mudFinger - 0.50) * 0.15;
                pMsoft = smoothstep(0.32, 0.68, mudField + heightBias) * (1.0 - wL);
#if defined(TERRAIN_HYPER_PHOTO_FAST)
                mudSheen = pMsoft * clamp(mudTrough * 0.55, 0.0, 0.55);
#else
                if (hyperPhotoFast) mudSheen = pMsoft * clamp(mudTrough * 0.55, 0.0, 0.55);
#endif
            }
            float pDrySoft = max(1.0 - pMsoft, 0.0);

            vec3 photoAlb = pDrySoft * drySoil + pMsoft * wetMudCol;
            albedo = mix(albedo, photoAlb, 1.0 - snowMask);

            // STAGE C: Outer damp earth moisture-soak halo + ragged drying mud crumbs fading into sunlit dry dirt
            if (needMudPhoto) {
                dampSoak = smoothstep(0.02, 0.46, mTight * (0.90 + 0.20 * mudFinger)) * pDrySoft * (1.0 - wL);
                if (dampSoak > 0.005) {
                    float dryCrumbs = smoothstep(0.68, 0.88, tgNoise(p * 17.5 + warp * 1.4)) * dampSoak * smoothstep(0.32, 0.72, rhS.g);
                    albedo = mix(albedo, wetMudCol * 1.08, dryCrumbs * 0.65);
                    albedo *= mix(1.0, 0.82, dampSoak);
                }
            }
)GLSL"
        + R"GLSL(
            // Textured earthy damp-soil normals composed in true 3D displaced terrain tangent frame (v_geoNormal)!
            vec3 worldDryN = normalize(vec3(nrmS.x * 1.12, max(nrmS.z, 0.26), -nrmS.y * 1.12));
            vec3 worldPhotoN = worldDryN;
            if (pMsoft > 0.005) {
                vec3 mudRawN = normalize(vec3(nrmM.x * 0.96, max(nrmM.z, 0.36), -nrmM.y * 0.96));
                vec3 worldMudN = normalize(mix(worldDryN, mudRawN, 0.55));
                worldPhotoN = normalize(pDrySoft * worldDryN + pMsoft * worldMudN);
            }
            vec3 gN = normalize(v_geoNormal);
            vec3 gT = normalize(vec3(1.0, -gN.x / max(gN.y, 0.25), 0.0));
            vec3 gB = normalize(cross(gN, gT));
            worldPhotoN = normalize(gT * worldPhotoN.x + gN * worldPhotoN.y + gB * worldPhotoN.z);
            N = normalize(mix(N, worldPhotoN, 1.0 - snowMask));
            // Subtle softening ONLY inside rain-sheen troughs so earthy damp granules stay crisp (ZERO flat grey spots!)
            float mudPuddle = clamp(mudTrough * pMsoft, 0.0, 1.0);
            float glossyWet = clamp(mudPuddle * 0.55, 0.0, 1.0);
            if (glossyWet > 0.005) {
                N = normalize(mix(N, vec3(0.0, 1.0, 0.0), glossyWet * 0.38));
            }

            // Dual-regime mud roughness: crumbly humus ridges (0.46-0.66) vs damp rain-sheen micro-troughs (0.16-0.26)!
)GLSL"
        + R"GLSL(
            float dryRough = clamp(rhS.r * 1.18, 0.82, 0.92) - 0.10 * smoothstep(0.6, 0.9, mudFinger);
            float mudRough = clamp(mix(rhM.r, 0.24, mudTrough * 0.50), 0.16, 0.66);
            float photoRough = pDrySoft * dryRough + pMsoft * mudRough;
            photoRough = mix(photoRough, photoRough * 0.80, dampSoak);
            rough = mix(rough, photoRough, 1.0 - snowMask);
            specBoost = mix(specBoost, mix(0.10, 1.25, clamp(mudPuddle * 0.90 + pMsoft * 0.28, 0.0, 1.0)), 1.0 - snowMask);
            // Specular AA on photogrammetry micro-normals to eliminate pan shimmer!
            vec3 dTNx = dFdx(N); vec3 dTNy = dFdy(N);
            float tnVar = clamp(dot(dTNx, dTNx) + dot(dTNy, dTNy), 0.0, 1.0);
            rough = sqrt(clamp(rough * rough + tnVar * 0.55, 0.14, 0.98));
            // Slight moisture variation and shallow capillary troughs on the simulation grid.
)GLSL"
        + R"GLSL(
            if (pMsoft > 0.32 && depth < 0.03 && paving < 0.25) {
                // Continuous world-space moisture variation: no floor()/fract() lattice, so no tile seams.
                float mudRhythm = smoothstep(0.32, 0.78, pMsoft) * (1.0 - smoothstep(0.0, 0.03, depth))
                                * (1.0 - paving) * (1.0 - snowMask);
                float moist = tgNoise(p * 0.83 + vec2(3.7, 9.1)) * 0.6 + tgNoise(p * 2.11 + vec2(5.3, 1.2)) * 0.4;
                albedo *= mix(1.0, 0.945 + 0.11 * moist, mudRhythm);
            }
)GLSL"
        + R"GLSL(
            if (u_hasHdri != 0 && pMsoft > 0.04) {
                vec3 Rm = reflect(-Vpom, N);
                float hu = atan(Rm.z, Rm.x) * 0.15915494 + 0.5;
                float hv = acos(clamp(Rm.y, -1.0, 1.0)) * 0.31830989;
                vec3 mudEnv = textureLod(u_hdriTex, vec2(hu, hv), clamp(rough * 4.2, 0.55, 4.2)).rgb;
                mudEnv = mudEnv / (vec3(1.0) + mudEnv * 0.32);
                float NoVm = clamp(dot(N, Vpom), 0.04, 1.0);
                float fresM = 0.025 + 0.975 * pow(1.0 - NoVm, 5.0);
                float wetReflW = clamp(pMsoft * (0.14 + 0.52 * mudTrough), 0.0, 1.0);
                vec3 Hm = normalize(u_keyDir + Vpom);
                float puddleGlint = tgDggx(max(dot(N, Hm), 0.0), 0.058) * 0.036 * sh * (pMsoft * (0.28 + 0.72 * mudTrough));
                puddleGlint = puddleGlint / (1.0 + puddleGlint * 0.85);
                hyperWetEnvSpec = mudEnv * vec3(0.76, 0.72, 0.68) * wetReflW * (0.035 + 0.28 * fresM) * mix(0.35, 1.0, sh)
                                + u_keyColor * (puddleGlint * 1.40);
            }
            } else {
                N = normalize(v_geoNormal);
                rough = 0.86;
                specBoost = 0.0;
            }
        } else {
            vec2 soilMacro = p*6.5;
            vec2 soilFine = p*15.5;
            float hMacro = tgNoise(soilMacro);
            float hFine = tgNoise(soilFine);
            vec2 gM = vec2(tgNoise(soilMacro+vec2(0.18,0.0)),tgNoise(soilMacro+vec2(0.0,0.18)))-hMacro;
            vec2 gF = vec2(tgNoise(soilFine+vec2(0.18,0.0)),tgNoise(soilFine+vec2(0.0,0.18)))-hFine;
            vec2 g = (gM*0.62 + gF*0.38)*0.42;
            N = normalize(vec3(N.x-g.x, N.y, N.z-g.y));
            float hSoil = hMacro*0.65 + hFine*0.35;
            albedo = pow(max(albedo,vec3(0.0)),vec3(1.09))*mix(vec3(0.91,0.89,0.84),vec3(1.07,1.04,0.98),hSoil);
)GLSL"
        + R"GLSL(
            float wetPebble = smoothstep(0.76,0.95,hFine)*smoothstep(0.45,0.85,hMacro);
            rough = mix(rough,0.26,wetPebble);
            specBoost += wetPebble*0.26;
        }
#else
        vec2 soilMacro = p*6.5;
        vec2 soilFine = p*15.5;
        float hMacro = tgNoise(soilMacro);
        float hFine = tgNoise(soilFine);
        vec2 gM = vec2(tgNoise(soilMacro+vec2(0.18,0.0)),tgNoise(soilMacro+vec2(0.0,0.18)))-hMacro;
        vec2 gF = vec2(tgNoise(soilFine+vec2(0.18,0.0)),tgNoise(soilFine+vec2(0.0,0.18)))-hFine;
        vec2 g = (gM*0.62 + gF*0.38)*0.42;
        N = normalize(vec3(N.x-g.x, N.y, N.z-g.y));
        float hSoil = hMacro*0.65 + hFine*0.35;
        albedo = pow(max(albedo,vec3(0.0)),vec3(1.09))*mix(vec3(0.91,0.89,0.84),vec3(1.07,1.04,0.98),hSoil);
        float wetPebble = smoothstep(0.76,0.95,hFine)*smoothstep(0.45,0.85,hMacro);
        rough = mix(rough,0.26,wetPebble);
        specBoost += wetPebble*0.26;
#endif
        }
)GLSL"
        + R"GLSL(
        if (u_hasSimElev != 0) {
            vec3 elevN = normalize(v_geoNormal);
            float slopeMag = length(elevN.xz) / max(elevN.y, 0.20);
            float elevH = max(v_worldPos.y, 0.0);
            float cliffW = smoothstep(0.38, 0.78, slopeMag) * smoothstep(0.14, 0.48, elevH) *
                           (1.0 - paving * 0.94) * (1.0 - snowMask);
            if (cliffW > 0.005) {
                // Triplanar-style horizontal + vertical rock-face coordinates (zero vertical UV stretching!)
                float horizCoord = p.x * 1.10 + p.y * 0.55;
                float rockWarp = tgNoise(vec2(horizCoord * 1.65, elevH * 0.85));
                float bandA = sin(elevH * 11.5 + rockWarp * 3.6);
                float bandB = sin(elevH * 23.0 - rockWarp * 2.1 + tgNoise(vec2(horizCoord * 3.8, elevH * 1.9)) * 2.4);
                float ledgeCrevice = smoothstep(0.68, 0.97, abs(bandA));
                float crackVert = tgNoise(vec2(horizCoord * 4.4 + bandA * 0.18, elevH * 1.15));
                float fineGrit = tgNoise(vec2(horizCoord * 11.0, elevH * 6.5));
                float strata = (0.72 + 0.24 * bandA + 0.14 * bandB) * (0.78 + 0.22 * fineGrit);
                strata *= mix(1.0, 0.54, ledgeCrevice * 0.65);
                strata *= mix(0.76, 1.08, smoothstep(0.28, 0.76, crackVert));
                float toeAo = mix(0.42, 1.0, smoothstep(0.04, 0.90, elevH));
                vec3 darkBasalt = vec3(0.145, 0.128, 0.112);
                vec3 warmSandstone = vec3(0.305, 0.248, 0.195);
                vec3 cliffRock = mix(darkBasalt, warmSandstone, clamp(0.45 + 0.35 * bandA + 0.22 * (crackVert - 0.5), 0.0, 1.0));
                cliffRock *= strata * toeAo;
                albedo = mix(albedo, cliffRock, cliffW * 0.93);
                // Craggy triplanar rock normal so sunlight catches sedimentary rock ledges & vertical fractures
                vec3 rockN = normalize(elevN + vec3((crackVert - 0.5) * 0.58, bandB * 0.34, (fineGrit - 0.5) * 0.42));
                N = normalize(mix(N, rockN, cliffW * 0.86));
                rough = mix(rough, clamp(0.84 - 0.14 * fineGrit, 0.66, 0.92), cliffW * 0.90);
                specBoost = mix(specBoost, 0.08, cliffW * 0.85);
            }
            float altLift = mix(0.90, 1.12, smoothstep(0.10, 3.60, elevH));
            albedo *= altLift;
        }
    } else {
        vec2 pxUv = clamp(localUv, vec2(0.5 / 64.0), vec2(63.5 / 64.0));
        vec3 texSrgb = texture(u_atlasTex, (vec2(aCol, aRow) + pxUv) / u_atlasGrid).rgb;
        albedo = tgToLinear(texSrgb);
        rough = 0.88;
        specBoost = 0.03;
    }
)GLSL"
        + R"GLSL(
#if !defined(ANTS_WEBGL)
    vec3 embers = vec3(0.0);
    if (u_hyperrealism != 0) {
        float damp = bankMoisture(hAboveWater,v_ground.z,pores);
        float slick = damp*(1.0-smoothstep(0.0,0.070,abs(hAboveWater)))*0.52;
        if (paving > 0.005) {
            // Follow the view ray through the bevel and then trace toward the key light.
            vec2 ray = V.xz / max(V.y,0.38) * 0.085;
            vec2 hit = p;
            vec3 slab = tgSlateSurface(hit);
            float gap = 1.0-slab.z;
            for (int i=1; i<=6; ++i) {
                float t = float(i)/6.0;
                vec3 nextSlab = tgSlateSurface(p-ray*t);
                float nextGap = 1.0-t-nextSlab.z;
                if (nextGap <= 0.0) {
                    float f = clamp(gap/max(gap-nextGap,1e-5),0.0,1.0);
                    hit = p-ray*(t-(1.0-f)/6.0);
                    slab = mix(slab,nextSlab,f);
                    break;
                }
                gap = nextGap;
                slab = nextSlab;
            }
            float cover = 0.0;
            for (int i=1; i<=3; ++i) {
                float t = float(i)*0.21;
                if (slab.z+t >= 1.0) break;
                vec2 probe = hit + u_keyDir.xz * (0.085*t/max(u_keyDir.y,0.28));
                cover = max(cover,tgSlateSurface(probe).z-slab.z-t);
            }
            pomShadow = mix(pomShadow,1.0-0.72*smoothstep(0.01,0.32,cover),paving);
            vec2 grad = vec2(tgSlateSurface(hit+vec2(0.014,0)).z,tgSlateSurface(hit+vec2(0,0.014)).z)-slab.z;
            vec3 grain = vec3(0.0,0.0,1.0);
            vec2 rh = vec2(pores);
            if (u_hasPhotoTex != 0) {
                grain = textureLod(u_photoNormalArr,vec3(hit*0.41,0.0),1.5).xyz*2.0-1.0;
                rh = textureLod(u_photoRhArr,vec3(hit*0.41,0.0),1.5).rg;
            }
            vec3 faceN = normalize(v_geoNormal+vec3(-grad.x,0.0,-grad.y)*3.8+vec3(grain.x,0.0,-grain.y)*0.49);
            vec3 stone = mix(vec3(0.042,0.047,0.050),vec3(0.135,0.132,0.124),smoothstep(0.0,0.60,slab.y));
            stone = mix(stone,vec3(0.245,0.217,0.175),smoothstep(0.60,1.0,slab.y));
            float fleck = tgNoise(hit*78.0);
            stone += aaFine*(vec3(0.072,0.025,0.006)*(1.0-smoothstep(0.04,0.16,fleck))
                            + vec3(0.105,0.10,0.09)*smoothstep(0.84,0.96,fleck));
            float moss = smoothstep(0.36,0.69,tgNoise(hit*2.6)*0.68+pores*0.32+damp*0.20);
            vec3 joint = mix(vec3(0.048,0.040,0.032),vec3(0.071,0.101,0.024),moss)*(0.68+0.58*pores);
            float moisture = smoothstep(0.56,0.86,tgNoise(hit*1.5)*0.72+pores*0.28+damp*0.3);
            float face = smoothstep(0.05,0.92,slab.x-moss*0.19);
            stone *= (0.72+0.32*rh.y+0.22*pores)*(1.0-0.26*moisture);
            float grit = (1.0-smoothstep(0.45,0.94,m0.b))*smoothstep(0.30,0.73,pores);
            albedo = mix(albedo,mix(joint,stone,face),paving*(1.0-grit));
            N = normalize(mix(N,faceN,paving));
            rough = mix(rough,mix(0.94,mix(0.56+0.24*rh.x,0.34,moisture),face),paving);
            specBoost = mix(specBoost,0.14+0.45*moisture,paving);
        }
)GLSL"
        + R"GLSL(
        albedo *= mix(1.0,0.72,damp)*mix(vec3(1.0),vec3(0.46,0.42,0.39),slick);
        rough = mix(mix(rough,0.30,damp),0.065+0.065*pores,slick);
        specBoost = mix(specBoost,1.05,slick);
        rough = mix(rough,0.36+0.09*pores,damp*0.72);
)GLSL"
        + R"GLSL(        N = normalize(mix(N,v_geoNormal,slick*0.24));
        if (depth > 0.0) {
            float submerged = smoothstep(0.0,0.115,depth);
            N = normalize(mix(N,v_geoNormal,submerged));
            mudSheen *= 1.0-submerged;
            float deep = smoothstep(0.04,0.48,depth);
            // Isotropic ripple refraction (equal x/z frequencies) displaces the submerged bed lookup.
            vec2 rp = p + (vec2(tgNoise(p*5.3+u_time*0.31),tgNoise(p*5.3+vec2(7.3,2.9)-u_time*0.27))-0.5)*(0.035+0.07*deep);
            vec3 silt = mix(vec3(0.118,0.094,0.062),vec3(0.016,0.042,0.040),deep)*(0.74+0.46*pores);
            float pebFade = exp(-depth*5.5)*smoothstep(0.010,0.050,depth);
            vec4 gravel = tgGravelLayer(rp*4.6,0.68);
            vec3 wetPeb = mix(vec3(0.060,0.050,0.040),tgGravelColor(gravel.z)*vec3(0.30,0.26,0.21),0.72)
                        * (0.75+0.35*gravel.y);
            silt = mix(silt,wetPeb,gravel.x*aaPeb*0.55*pebFade);
            float caustic = abs(tgNoise(rp*3.1+u_time*0.14)-tgNoise(rp*4.4-u_time*0.11));
            float causticFade = smoothstep(0.025,0.095,depth)*exp(-depth*5.2);
            silt += vec3(0.026,0.022,0.013)*(1.0-smoothstep(0.0,0.046,caustic))*causticFade*sh;
            // Crisp wet foam line riding the waterline.
            float foam = smoothstep(0.0,0.004,depth)*(1.0-smoothstep(0.008,0.026,depth))*(0.55+0.45*tgNoise(p*13.0+u_time*0.2));
            silt = mix(silt,vec3(0.34,0.33,0.29)*(0.4+0.6*sh),foam*0.25);
            albedo = mix(albedo,silt,submerged);
            specBoost *= 1.0-submerged;
            hyperWetEnvSpec *= 1.0-submerged;
        }
        if (u_hasHdri != 0 && damp > 0.001 && depth < 0.055) {
            float reflection = 1.0-smoothstep(0.0,0.055,depth);
            vec3 R = reflect(-V,N);
            vec2 uv = vec2(atan(R.z,R.x)*0.15915494+0.5,acos(clamp(R.y,-1.0,1.0))*0.31830989);
            vec3 sky = textureLod(u_hdriTex,uv,rough*4.0).rgb;
            float fresWet = 0.03+0.97*pow(1.0-clamp(dot(N,V),0.04,1.0),5.0);
            hyperWetEnvSpec += reflection*sky/(1.0+sky*0.20)*(0.045*damp+(0.065+0.32*fresWet)*slick)*mix(0.45,1.0,sh);
            hyperWetEnvSpec += reflection*u_keyColor*tgDggx(max(dot(N,normalize(V+u_keyDir)),0.0),0.032)*0.025*sh*slick;
        }
)GLSL"
        + R"GLSL(
        float scorch = 0.0;
        vec2 burnP = p;
        if (u_glowCount > 0) {
            burnP += 0.14*(vec2(pores,tgNoise(p*3.7))-0.5);
            // Nearest emitter plus four neighbors covers the 0.56 radius even across tile corners.
            const vec2 anchor = vec2(0.4844,0.82);
            vec2 nearest = floor(burnP-anchor+0.5);
            const vec2 taps[5] = vec2[5](vec2(0),vec2(1,0),vec2(-1,0),vec2(0,1),vec2(0,-1));
            for (int i=0; i<5; ++i) {
                vec2 tile = nearest+taps[i];
                vec2 center = tile+anchor;
                float dist = length(burnP-center);
                if (dist >= 0.56) continue;
                float flag = textureLod(u_mapTex,(tile+0.5)/u_mapSize,0.0).g;
                scorch += flag*(1.0-smoothstep(0.14,0.56,dist));
            }
        }
        if (scorch > 0.001) {
            float ash = min(scorch,1.0);
            albedo = mix(albedo,vec3(0.015,0.012,0.010)*(0.54+pores),ash);
            rough = mix(rough,0.94,ash);
            float cracks = abs(tgNoise(burnP*11.0)-0.5);
            float coal = smoothstep(0.77,0.91,tgNoise(p*32.0));
            float heat = 0.72+0.28*sin(u_time*3.7+pores*12.0);
            float emberMask = smoothstep(0.32,0.88,ash);
            emberMask *= emberMask;
            embers = vec3(1.25,0.135,0.009)*emberMask*heat*(coal+0.18*(1.0-smoothstep(0.0,0.029,cracks)));
        }
    }
)GLSL" R"GLSL(
    if (u_hasSimElev == 3) {
        // VOLCANO.LVL (#418): charred vesicular basalt, drifted grey ash, rust cinders and a network of thin
        // magma fissures that glow through the crust; the terrace lip catches the caldera's heat from below.
        vec2 q = p + 0.45*vec2(tgNoise(p*0.61), tgNoise(p*0.61+vec2(5.1,2.3)));
        float ashF = smoothstep(0.46, 0.80, tgNoise(q*0.42)*0.72 + tgNoise(q*2.6)*0.28);
        float vesic = tgNoise(q*26.0);
        float plate = tgNoise(q*5.2);
        vec3 basalt = mix(vec3(0.122,0.116,0.119), vec3(0.248,0.225,0.207), plate);
        basalt *= 0.70 + 0.42*smoothstep(0.22,0.78,vesic);
        float rust = smoothstep(0.64, 0.90, tgNoise(q*1.25+vec2(11.0,4.0)));
        basalt = mix(basalt, vec3(0.120,0.046,0.024), rust*0.58);
        vec3 ash = mix(vec3(0.19,0.18,0.17), vec3(0.32,0.30,0.28), tgNoise(q*9.0));
        float shade = clamp(0.65 + dot(albedo, vec3(0.55)), 0.65, 1.45);
        albedo = mix(basalt, ash, ashF*0.78) * shade;
        rough = mix(rough, mix(0.90, 0.58, (1.0-ashF)*smoothstep(0.55,0.92,vesic)), 0.55);
        specBoost = mix(specBoost, 0.22, 1.0-ashF);
        // Ridged noise fissures, sparse and away from the ash drifts.
        float r1 = abs(tgNoise(q*0.95) - 0.5);
        float r2 = abs(tgNoise(q*2.7+vec2(3.7,8.1)) - 0.5);
        float fis = 1.0 - smoothstep(0.004, 0.030 + 0.020*plate, r1 + 0.16*r2);
        float mask = smoothstep(0.38, 0.62, tgNoise(q*0.33+vec2(17.0,9.0))) * (1.0-ashF*0.85);
        float pulse = 0.78 + 0.22*sin(u_time*1.7 + tgNoise(q*0.5)*9.0);
        float core = 1.0 - smoothstep(0.0, 0.012, r1 + 0.16*r2);
        vec3 emis = (vec3(1.35,0.24,0.025)*fis + vec3(1.6,0.95,0.30)*core) * mask * pulse;
        albedo = mix(albedo, vec3(0.012,0.006,0.004), fis*mask*0.85);
        // Rim heat: a narrow warm band along the rounded lip where the caldera's glow spills over.
        float rim = 1.0 - smoothstep(0.5, 0.74, volcanoRim(v_worldPos.xz));
        albedo *= 1.0 - 0.35*rim;
        emis += vec3(0.30,0.07,0.010) * rim * (0.75+0.25*sin(u_time*0.9+p.y*0.7));
        if (u_hyperrealism != 0) embers += emis;
        else albedo += emis * 0.35;
    }
#endif
    // Gentle slowly drifting sunlit cloud shadows & warm sunbeams synchronized with sky, apron & water
    mat2 cRot = mat2(0.80, 0.60, -0.60, 0.80);
    vec2 cloudP = cRot * (p * 0.046) - vec2(u_time * 0.030, u_time * 0.017);
    float cA = tgNoise(cloudP);
    float canopy = (u_quality >= 2)
        ? smoothstep(0.32, 0.74, cA * 0.66 + tgNoise(mat2(0.54, -0.84, 0.84, 0.54) * cloudP * 2.05 + vec2(5.7, 11.3)) * 0.34)
        : smoothstep(0.32, 0.74, cA);
    float dappleSun = mix(0.78, 1.14, canopy);
    vec3 dappleTint = mix(vec3(0.91, 0.96, 1.08), vec3(1.07, 1.01, 0.91), canopy);
    if (u_stormParams.x > 0.001) {
        float sWet = clamp(u_stormParams.x, 0.0, 1.0);
        dappleSun = mix(dappleSun, 0.94, sWet);
        dappleTint = mix(dappleTint, vec3(0.95, 0.98, 1.05), sWet);
    }
    if (u_snowParams.x > 0.001) {
        float sCov = clamp(u_snowParams.x, 0.0, 1.0);
        dappleSun = mix(dappleSun, mix(0.90, 1.06, canopy), sCov);
        dappleTint = mix(dappleTint, vec3(0.94, 0.98, 1.05), sCov);
    }

    float NoL = max(dot(N, u_keyDir), 0.0);
    float NoF = max(dot(N, u_fillDir), 0.0);
    float keyNorm = max(u_keyDir.y, 0.28);
)GLSL"
        + R"GLSL(    float effSh = sh * pomShadow;
    float sunFactor = (NoL / keyNorm) * mix(1.0 - u_shadowStrength, 1.0, effSh) * dappleSun;
    vec3 shadowCool = mix(vec3(0.72, 0.85, 1.22), vec3(1.0), effSh);
    vec3 lit = albedo * (u_keyColor * dappleTint * sunFactor * 0.29 + u_skyColor * 0.20 * u_lightMix.x * shadowCool + u_fillColor * NoF * 0.14);

    if (u_pbrFloor != 0) {
        vec3 H = normalize(u_keyDir + V);
        float NoH = max(dot(N, H), 0.0);
        float NoV = max(dot(N, V), 0.05);
        float omV = 1.0 - NoV;
        float omV2 = omV * omV;
        float fres = 0.04 + 0.96 * (omV2 * omV2 * omV);
        float ggx = tgDggx(NoH, max(rough * rough, 0.035));
        float nh2 = NoH * NoH;
        float nh4 = nh2 * nh2;
        float nh16 = nh4 * nh4 * nh4 * nh4;
        float nh32 = nh16 * nh16;
        float sandSparkle = (u_quality >= 2 && wS > 0.05)
            ? (wS * smoothstep(0.86, 0.97, tgNoise(p * 62.0)) * nh32 * 0.42 * aaSpark)
            : 0.0;
        float mudGloss = mudSheen * (nh32 * nh4 * nh4 * nh4) * 0.11 * NoL;
        lit += u_keyColor * (ggx * specBoost * 0.045 * NoL + sandSparkle + mudGloss) * sh + hyperWetEnvSpec * u_lightMix.x;
        lit += (u_skyColor * fres * specBoost * 0.08 + u_skyColor * vec3(0.75, 0.78, 0.80) * mudSheen * (0.008 * (0.40 + 0.60 * fres) * (0.45 + 0.55 * sh))) * u_lightMix.x;
        if (u_stormParams.x > 0.001) {
            float sWet = clamp(u_stormParams.x, 0.0, 1.0);
            float sFlash = clamp(u_stormParams.y, 0.0, 1.0);
            vec3 wetSkyRefl = (u_skyColor * 0.20 + u_keyColor * (0.015 + 0.050 * sFlash)) * (0.28 + 0.72 * fres);
            float nh2s = NoH * NoH;
            float nh4s = nh2s * nh2s;
)GLSL"
        + R"GLSL(            float nh16s = nh4s * nh4s * nh4s * nh4s;
            float wetGlint = (nh16s * nh16s * nh16s) * NoL * sh * (0.03 + 0.14 * stormPuddle);
            lit += (wetSkyRefl * (mix(0.05, 0.34, stormPuddle) * sWet * (0.55 + 0.45 * sh)) +
                    (u_skyColor * 0.22 + u_keyColor * (0.04 + 0.09 * sFlash)) * (stormPuddleRing * 0.48) +
                    u_keyColor * (wetGlint * sWet)) * u_lightMix.x;
        }
        if (u_snowParams.x > 0.001 && snowMask > 0.06) {
)GLSL"
        + R"GLSL(
            float sCov = clamp(u_snowParams.x, 0.0, 1.0);
            float nh2w = NoH * NoH;
            float nh4w = nh2w * nh2w;
            float nh16w = nh4w * nh4w * nh4w * nh4w;
            float glintN = tgNoise(p * 48.0 + vec2(7.3, 13.9));
            float glintCell = smoothstep(0.82, 0.96, glintN);
            float snowGlint = glintCell * (nh16w * nh4w) * NoL * sh * snowMask * sCov * (0.48 * aaPeb + 0.14);
            float snowSheen = fres * snowMask * sCov * 0.075 * (0.45 + 0.55 * sh);
            lit += u_keyColor * vec3(0.92, 0.97, 1.05) * snowGlint + u_skyColor * snowSheen * u_lightMix.x;
        }
    }
)GLSL"
        + R"GLSL(
    if (u_glowCount > 0) {
        for (int i = 0; i < 8; ++i) {
            if (i >= u_glowCount) break;
            vec4 glw = u_glows[i];
            float d = length(p - glw.xy) / max(glw.z, 0.25);
            float flick = u_hyperrealism != 0
                ? (0.80 + 0.14 * sin(u_time * 13.7 + float(i) * 2.3) + 0.08 * sin(u_time * 27.3 + float(i) * 5.1))
                : (0.86 + 0.14 * sin(u_time * 10.5 + float(i) * 2.3));
            vec3 gDir = normalize(vec3(glw.x - p.x, 0.9, glw.y - p.y));
            float gWrap = 0.65 + 0.35 * max(dot(N, gDir), 0.0);
            float fall = u_hyperrealism != 0 ? exp(-d * d * 5.8) * 0.72 : exp(-d * d * 2.1);
            vec3 gCol = u_hyperrealism != 0 ? u_glowColors[i] * vec3(1.18, 0.78, 0.34) : u_glowColors[i];
            lit += (albedo + vec3(0.05)) * gCol * fall * glw.w * flick * gWrap;
        }
    }

#if !defined(ANTS_WEBGL)
    if (u_hyperrealism != 0) {
        float d = max(0.0,u_waterY-v_worldPos.y);
        float optD = pondOpticalDepth(d, V.y);
        lit = lit * exp(-vec3(1.3,0.4,0.0)*optD) + embers;
    }
#endif
    vec3 outCol = applyFlyoverHaze(u_hyperrealism != 0 ? lit * 1.06 * u_lightMix.z : tgToSrgb(tgAces(lit * 1.06 * u_lightMix.z)), v_worldPos);
    if (u_gridAlpha > 0.001) {
        vec2 gridD = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(1e-4));
        float line = 1.0 - clamp(min(gridD.x, gridD.y), 0.0, 1.0);
        vec2 majD = abs(fract(p / 5.0 - 0.5) - 0.5) / max(fwidth(p / 5.0), vec2(1e-4));
        float majLine = 1.0 - clamp(min(majD.x, majD.y), 0.0, 1.0);
        float alpha = clamp(line * u_gridAlpha + majLine * u_gridAlpha * 0.38, 0.0, 0.65);
        outCol = mix(outCol, u_gridColor, alpha);
    }

    fragColor = vec4(applyFog3State(outCol, fogSt), 1.0);
#endif
#endif
}
)GLSL";
    return source.c_str();
}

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

const char* pondBankFs() {
    static const std::string source = std::string(R"GLSL(
in vec3 v_worldPos;
in vec3 v_worldNormal;
in vec3 v_color;
uniform sampler2D u_fogTex;
#if defined(ANTS_WEBGL)
uniform sampler2DArray u_detailLut;
#endif
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform int u_quality;
uniform int u_hyperrealism;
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
uniform vec4 u_snowParams;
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
    // Vertices are clamped strictly to [0, mapSize] on CPU -> zero discard enables hardware Early-Z!
    vec2 fogSt = vec2(1.0, 1.0);
    if (u_fogEnabled != 0) {
        float rawFog = texture(u_fogTex, clamp(xz / u_mapSize, vec2(0.001), vec2(0.999))).r;
        fogSt = vec2(smoothstep(0.08, 0.38, rawFog), smoothstep(0.60, 0.90, rawFog));
        if (fogSt.x < 0.005) {
            fragColor = vec4(0.0, 0.0, 0.0, 1.0);
            return;
        }
    }
    vec3 N = normalize(v_worldNormal);
    float NoL = max(dot(N, u_keyDir), 0.0);
    float NoF = max(dot(N, u_fillDir), 0.0);
    float yDepth = clamp(-v_worldPos.y / 1.35, 0.0, 1.0);
    // Natural wet riverbank loam -> damp submerged pebble slope seamlessly merging into the recessed pond floor
    vec2 bankUv = xz + vec2(0.32, 0.28) * v_worldPos.y;
    float siltVar = 0.86 + 0.28 * pbNoise(bankUv * 3.8 + vec2(1.9, 4.1));
    float pebVar = pbNoise(bankUv * 8.2 + vec2(3.1, 6.7));
    vec3 rimEarth = vec3(0.042, 0.037, 0.032) * siltVar;
    vec3 subShelf = mix(vec3(0.050, 0.048, 0.039), vec3(0.076, 0.070, 0.054), pebVar) * siltVar;
    vec3 subFloor = mix(vec3(0.042, 0.062, 0.060), vec3(0.072, 0.088, 0.078), pebVar) * siltVar;
    vec3 bankAlbedo = mix(mix(rimEarth, subShelf, smoothstep(0.04, 0.40, yDepth)), subFloor, smoothstep(0.48, 1.00, yDepth));
    if (u_snowParams.x > 0.001) {
        float sCov = clamp(u_snowParams.x, 0.0, 1.0);
        float rimFrost = smoothstep(0.32, 0.0, yDepth) * smoothstep(0.18, 0.78, N.y) * smoothstep(0.30, 0.78, pebVar) * sCov;
        bankAlbedo = mix(bankAlbedo, vec3(0.66, 0.78, 0.92), rimFrost * 0.72);
    }

    // 3D-projected organic cellular caustics (shifted along y so zero vertical stretching on steep bank walls!)
    float upFace = smoothstep(0.38, 0.92, N.y);
    float caust = 0.0;
    if (u_quality >= 1) {
#if defined(ANTS_WEBGL)
        vec2 cp = xz + vec2(0.55, 0.45) * v_worldPos.y;
        mat2 cR1 = mat2(0.866, 0.500, -0.500, 0.866);
        mat2 cR2 = mat2(0.500, -0.866, 0.866, 0.500);
        float c1 = texture(u_detailLut, vec3((cR1 * cp) * 0.175 + vec2(u_time * 0.022, -u_time * 0.015), 2.0)).a;
)GLSL" R"GLSL(
        float c2 = texture(u_detailLut, vec3((cR2 * cp) * 0.215 + vec2(-u_time * 0.018, u_time * 0.024) + vec2(0.43, 0.29), 2.0)).a;
        caust = clamp(max(c1, c2 * 0.85) * 0.65 + (c1 * c2) * 0.95, 0.0, 1.25) * smoothstep(0.18, 0.58, yDepth) * (0.22 + 0.78 * upFace);
#else
        vec2 cq = (xz + vec2(0.55, 0.45) * v_worldPos.y) * 1.38 + vec2(u_time * 0.14, -u_time * 0.09);
        float cEdge = 1.0;
        if (u_quality >= 2) {
)GLSL")
        + R"GLSL(            cq += vec2(sin(cq.y * 2.5 + u_time * 0.88), cos(cq.x * 2.4 - u_time * 0.76)) * 0.14;
            vec2 cip = floor(cq), cfp = fract(cq);
            float cd1 = 8.0, cd2 = 8.0;
            for (int cj = -1; cj <= 1; ++cj) {
                for (int ci = -1; ci <= 1; ++ci) {
                    vec2 cnb = vec2(float(ci), float(cj));
                    float ch1 = pbHash(cip + cnb), ch2 = pbHash(cip + cnb + vec2(17.3, 31.7));
                    vec2 cpt = cnb + 0.5 + 0.35 * vec2(sin(u_time * 1.12 + ch1 * 6.28318), cos(u_time * 1.04 + ch2 * 6.28318));
                    vec2 cdiff = cpt - cfp;
                    float cdist = dot(cdiff, cdiff);
                    if (cdist < cd1) { cd2 = cd1; cd1 = cdist; }
                    else if (cdist < cd2) { cd2 = cdist; }
                }
            }
            cEdge = sqrt(cd2) - sqrt(cd1);
        } else {
            vec2 cqs = cq - 0.5;
            vec2 cip = floor(cqs), cfp = fract(cqs);
            float cd1 = 8.0, cd2 = 8.0;
            for (int cj = 0; cj <= 1; ++cj) {
                for (int ci = 0; ci <= 1; ++ci) {
                    vec2 cnb = vec2(float(ci), float(cj));
                    vec2 ch = vec2(pbHash(cip + cnb), pbHash(cip + cnb + vec2(17.3, 31.7)));
                    vec2 cph = fract(ch + vec2(u_time * 0.18, -u_time * 0.16));
                    vec2 ctri = abs(cph * 2.0 - 1.0);
                    vec2 corb = (ctri * ctri * (3.0 - 2.0 * ctri) - 0.5) * 0.52;
                    vec2 cdiff = cnb + corb - cfp;
                    float cdist = dot(cdiff, cdiff);
                    if (cdist < cd1) { cd2 = cd1; cd1 = cdist; }
                    else if (cdist < cd2) { cd2 = cdist; }
                }
            }
            cEdge = sqrt(cd2) - sqrt(cd1);
        }
        caust = pow(clamp(1.0 - smoothstep(0.0, 0.24, cEdge), 0.0, 1.0), 2.3) * smoothstep(0.18, 0.58, yDepth) * (0.22 + 0.78 * upFace);
#endif
    }

    // Snell's-law underwater wall shading: steep banks stay rich & grounded, opening seamlessly into Pass 1 at y = -1.35
    float sunUp = clamp(u_keyDir.y, 0.18, 1.0);
    float rimAo = mix(0.68, 0.86, smoothstep(0.0, 0.85, yDepth));
    float keyTerm = mix(NoL * 0.16 + 0.10, 0.30 * (0.52 + 0.48 * sunUp), smoothstep(0.50, 1.0, yDepth));
    vec3 bankLight = (u_keyColor * keyTerm + u_skyColor * mix(0.19, 0.23, yDepth) * u_lightMix.x + u_fillColor * mix(NoF * 0.11, 0.13, yDepth)) * rimAo;
    vec3 bankLit = bankAlbedo * bankLight + (bankAlbedo * 0.55 + vec3(0.026, 0.056, 0.062)) * u_keyColor * vec3(0.76, 1.04, 1.00) * (caust * 0.28 * (0.45 + 0.55 * sunUp));

    // Seamless Beer-Lambert absorption matching Pass 1 crystal-clear pond floor right at y = -1.35
    float optD = mix(0.18, 1.45, yDepth);
)GLSL"
        + R"GLSL(    vec3 trans = (u_hyperrealism != 0) ? exp(-vec3(1.26, 0.54, 0.40) * optD) : exp(-vec3(1.22, 0.42, 0.24) * optD);
    vec3 scatterAlbedo = (u_hyperrealism != 0)
        ? mix(vec3(0.018, 0.082, 0.092), vec3(0.008, 0.068, 0.104), yDepth)
        : mix(vec3(0.008, 0.082, 0.108), vec3(0.008, 0.088, 0.132), yDepth);
    if (u_hyperrealism != 0) {
        bankLit = bankAlbedo * (bankLight * 0.96) + (bankAlbedo * 0.55 + vec3(0.022, 0.032, 0.024)) * u_keyColor * vec3(1.04, 0.96, 0.80) * (caust * 0.20 * (0.45 + 0.55 * sunUp));
    }
    if (u_snowParams.x > 0.001) {
)GLSL"
        + R"GLSL(
        vec3 winterBankScatter = mix(vec3(0.010, 0.078, 0.148), vec3(0.006, 0.056, 0.146), yDepth);
        scatterAlbedo = mix(scatterAlbedo, winterBankScatter, clamp(u_snowParams.x, 0.0, 1.0) * 0.72);
    }
    vec3 scatterLight = u_keyColor * (0.14 * (0.48 + 0.52 * sunUp)) + u_skyColor * 0.27 * u_lightMix.x + u_fillColor * 0.12;
    vec3 lit = bankLit * trans + scatterAlbedo * scatterLight * (1.0 - trans);
    vec3 outCol = u_hyperrealism != 0 ? lit * 1.08 * u_lightMix.z : pbToSrgb(pbAces(lit * 1.08 * u_lightMix.z));
    if (u_flyoverFog.a > 0.001) {
        float camDist = length(v_worldPos - u_cameraPos);
        float distHaze = smoothstep(u_flyoverFogDist.x, u_flyoverFogDist.y, camDist);
        float edgeD = min(min(xz.x, u_mapSize.x - xz.x), min(xz.y, u_mapSize.y - xz.y));
        float edgeHaze = smoothstep(u_flyoverFogDist.z, 0.15, edgeD);
        float haze = clamp(max(distHaze * 0.86, edgeHaze), 0.0, 1.0) * u_flyoverFog.a;
)GLSL"
        + R"GLSL(        outCol = mix(outCol, u_flyoverFog.rgb, haze);
    }
    if (u_fogEnabled != 0) {
        float luma = dot(outCol, vec3(0.2126, 0.7152, 0.0722));
        vec3 shroudCol = mix(vec3(luma), outCol, 0.44) * vec3(0.38, 0.43, 0.54);
        outCol = mix(shroudCol, outCol, fogSt.y) * fogSt.x;
    }
    fragColor = vec4(outCol, 1.0);
}
)GLSL";
    return source.c_str();
}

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
    vec2 fogSt = vec2(1.0, 1.0);
    if (u_fogEnabled != 0) {
        float rawFog = texture(u_fogTex, clamp(v_xz / u_mapSize, vec2(0.001), vec2(0.999))).r;
        fogSt = vec2(smoothstep(0.08, 0.38, rawFog), smoothstep(0.60, 0.90, rawFog));
    }
    float depthT = clamp(-v_y / 1.35, 0.0, 1.0);
    vec3 col = mix(vec3(0.045, 0.145, 0.165), vec3(0.014, 0.058, 0.095), depthT);
    if (u_fogEnabled != 0) {
        float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
        vec3 shroudCol = mix(vec3(luma), col, 0.44) * vec3(0.38, 0.43, 0.54);
        col = mix(shroudCol, col, fogSt.y) * fogSt.x;
    }
    fragColor = vec4(col, 1.0);
}
)GLSL";

}  // namespace
