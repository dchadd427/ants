// Shared GLSL 330 Core / 300 ES shaders for instanced rigid-node 3D ants and 221 map items,
// with RGBA32F texelFetch pose lookup (zero float-filtering extensions), 8-vec3 TeamColorBlock UBO,
// 32-entry MaterialBlock UBO, directional PBR lighting + shadow map, and instanced shadow depth pass.
// Included strictly by renderer_3d.cpp (never carries a #version line; gl_shader.cpp prepends the platform header).

#include <string>

namespace {

// Join long sources once at runtime. Adjacent literals count as one for -Woverlength-strings.
#include "shaders_3d_shadow_pcf.inc"

const char* pbrInstancedVs() {
    static const std::string source = std::string(R"GLSL(
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_color;
layout(location = 4) in uvec4 a_meta;     // x=nodeIdx, y=teamSlot (0/1/2), z=matIdx, w=flags (bit0=hasUv, bit1=eyelid, bit2=weatherWinter, bit3=weatherRain)
layout(location = 5) in vec4 i_posYaw;    // xyz=worldPos, w=yawRad
layout(location = 6) in vec4 i_animScale; // x=poseRowFloat, y=clipMaxRow, z=scale, w=jelloTopH
layout(location = 7) in vec4 i_teamMeta;  // x=teamId (0..3), y=allowUnderwater, z=fogExempt, w=phase
layout(location = 8) in uvec4 a_joints;   // glTF linear blend skinning pose-texture slot indices
layout(location = 9) in vec4 a_weights;   // glTF linear blend skinning normalized weights

uniform mat4 u_viewProj;
uniform sampler2D u_poseTex;
uniform int u_poseRows;
)GLSL" R"GLSL(uniform float u_blinkAngle;   // max local +X eyelid closure radians for ant models (0 for non-blinking assets)
uniform int u_lidCount;       // translation/scale eye parts replayed from the Blink clip (<= 16)
uniform vec4 u_lidIds[16];    // x=eye-part node, y=parent node (-1 = none)
uniform vec4 u_lidOpen[48];   // 3 row-major local 3x4 rows per eye part, open pose
uniform vec4 u_lidClosed[48]; // same, fully closed pose
uniform vec3 u_headPivot;     // model-space neck/head pivot for dynamic head tilt (#298)
uniform int u_weatherGear;    // 0=off, 1=snow winter jacket, 2=rain storm poncho
uniform vec4 u_jelloWobble; // xyz = shearX, shearZ, bellyBulge; w = enabled (>0)

out vec3 v_worldPos;
out vec3 v_worldNormal;
#ifndef ANTS_WEBGL
out vec3 v_eyeNormal;
out vec3 v_localPos;
out float v_instBaseY;
#endif
out vec4 v_color;
out vec2 v_uv;
flat out uint v_teamSlot;
flat out uint v_matIdx;
flat out uint v_flags;
out float v_teamId;
out float v_allowUnderwater;
out float v_fogExempt;

void main() {
    if ((((a_meta.w & 4u) != 0u) && u_weatherGear != 1) ||
        (((a_meta.w & 8u) != 0u) && u_weatherGear != 2)) {
        v_worldPos = vec3(0.0);
        v_worldNormal = vec3(0.0, 1.0, 0.0);
#ifndef ANTS_WEBGL
        v_eyeNormal = vec3(0.0, 1.0, 0.0);
        v_localPos = vec3(0.0);
        v_instBaseY = 0.0;
#endif
        v_color = vec4(1.0);
        v_uv = vec2(0.0);
        v_teamSlot = 0u;
        v_matIdx = 0u;
        v_flags = 0u;
        v_teamId = 0.0;
        v_allowUnderwater = 0.0;
        v_fogExempt = 0.0;
#ifdef PBR_CLIP_UNDERWATER
        gl_ClipDistance[0] = -1.0;
#endif
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    vec3 lp = a_pos;
    vec3 ln = a_normal;
    // Exact analytical local +X eyelid hinge rotation (zero 3x4 matrix-lerp collapse across 166-deg blinks,
    // works smoothly on Idle, Walk, Carry, Portraits, and Podium without freezing body breathing).
    if ((a_meta.w & 2u) != 0u && u_blinkAngle > 0.001 &&
        i_teamMeta.z >= -0.5 && i_teamMeta.z <= 1.5 && i_teamMeta.w > 0.001) {
        float ba = clamp(i_teamMeta.w, 0.0, 1.0) * u_blinkAngle;
        float cb = cos(ba);
        float sb = sin(ba);
        lp = vec3(lp.x, lp.y * cb - lp.z * sb, lp.y * sb + lp.z * cb);
        ln = vec3(ln.x, ln.y * cb - ln.z * sb, ln.y * sb + ln.z * cb);
    }
    if (u_jelloWobble.w > 0.01 && i_animScale.w > 0.01) {
        float topH = i_animScale.w;
        float h = clamp(lp.y / topH, 0.0, 1.0);
        float sway = h * h;
        float midW = sin(h * 3.14159265);
        lp.xz *= 1.0 + u_jelloWobble.z * midW;
        lp.x += u_jelloWobble.x * sway;
        lp.z += u_jelloWobble.y * sway;
        float dScale = 2.0 * h / topH;
        ln.x -= dScale * u_jelloWobble.x * ln.y;
        ln.z -= dScale * u_jelloWobble.y * ln.y;
    }

    vec3 mp = lp;
    vec3 mn = normalize(ln);
    if (u_poseRows > 0) {
        int maxR = u_poseRows - 1;
        float pr = clamp(i_animScale.x, 0.0, float(maxR));
        int rA = int(floor(pr));
        int rCap = clamp(int(floor(i_animScale.y + 0.5)), rA, maxR);
        int rB = min(rA + 1, rCap);
        float f = fract(pr);

        vec4 r0, r1, r2;
)GLSL" R"GLSL(
        if ((a_meta.w & 32u) != 0u) {
            r0 = vec4(0.0); r1 = vec4(0.0); r2 = vec4(0.0);
            int jIdx[4] = int[4](int(a_joints.x), int(a_joints.y), int(a_joints.z), int(a_joints.w));
            float jW[4] = float[4](a_weights.x, a_weights.y, a_weights.z, a_weights.w);
            for (int k = 0; k < 4; ++k) {
                if (jW[k] <= 0.0001) continue;
                int bx = jIdx[k] * 3;
                r0 += jW[k] * mix(texelFetch(u_poseTex, ivec2(bx + 0, rA), 0), texelFetch(u_poseTex, ivec2(bx + 0, rB), 0), f);
                r1 += jW[k] * mix(texelFetch(u_poseTex, ivec2(bx + 1, rA), 0), texelFetch(u_poseTex, ivec2(bx + 1, rB), 0), f);
                r2 += jW[k] * mix(texelFetch(u_poseTex, ivec2(bx + 2, rA), 0), texelFetch(u_poseTex, ivec2(bx + 2, rB), 0), f);
            }
        } else {
            int baseX = int(a_meta.x) * 3;
            r0 = mix(texelFetch(u_poseTex, ivec2(baseX + 0, rA), 0), texelFetch(u_poseTex, ivec2(baseX + 0, rB), 0), f);
            r1 = mix(texelFetch(u_poseTex, ivec2(baseX + 1, rA), 0), texelFetch(u_poseTex, ivec2(baseX + 1, rB), 0), f);
            r2 = mix(texelFetch(u_poseTex, ivec2(baseX + 2, rA), 0), texelFetch(u_poseTex, ivec2(baseX + 2, rB), 0), f);
)GLSL" R"GLSL(
            // Per-ant eyelid blink: blend the lid's local open/closed pose by the blink weight and compose it with the
            // parent's current animated pose, so the lid stays seated on the face during every body clip.
            if ((a_meta.w & 2u) != 0u && u_lidCount > 0 && i_teamMeta.w > 0.001 &&
                i_teamMeta.z >= -0.5 && i_teamMeta.z <= 1.5) {
                for (int li = 0; li < 16; ++li) {
                    if (li >= u_lidCount) break;
                    if (int(floor(u_lidIds[li].x + 0.5)) != int(a_meta.x)) continue;
                    float ph = clamp(i_teamMeta.w, 0.0, 1.0);
                    vec4 l0 = mix(u_lidOpen[li * 3 + 0], u_lidClosed[li * 3 + 0], ph);
                    vec4 l1 = mix(u_lidOpen[li * 3 + 1], u_lidClosed[li * 3 + 1], ph);
                    vec4 l2 = mix(u_lidOpen[li * 3 + 2], u_lidClosed[li * 3 + 2], ph);
                    vec4 p0 = vec4(1.0, 0.0, 0.0, 0.0), p1 = vec4(0.0, 1.0, 0.0, 0.0), p2 = vec4(0.0, 0.0, 1.0, 0.0);
                    int pn = int(floor(u_lidIds[li].y + 0.5));
                    if (pn >= 0) {
                        int pb = pn * 3;
                        p0 = mix(texelFetch(u_poseTex, ivec2(pb + 0, rA), 0), texelFetch(u_poseTex, ivec2(pb + 0, rB), 0), f);
                        p1 = mix(texelFetch(u_poseTex, ivec2(pb + 1, rA), 0), texelFetch(u_poseTex, ivec2(pb + 1, rB), 0), f);
                        p2 = mix(texelFetch(u_poseTex, ivec2(pb + 2, rA), 0), texelFetch(u_poseTex, ivec2(pb + 2, rB), 0), f);
                    }
                    vec3 lt = vec3(l0.w, l1.w, l2.w);
                    r0 = vec4(p0.x * l0.xyz + p0.y * l1.xyz + p0.z * l2.xyz, dot(p0.xyz, lt) + p0.w);
                    r1 = vec4(p1.x * l0.xyz + p1.y * l1.xyz + p1.z * l2.xyz, dot(p1.xyz, lt) + p1.w);
                    r2 = vec4(p2.x * l0.xyz + p2.y * l1.xyz + p2.z * l2.xyz, dot(p2.xyz, lt) + p2.w);
                    break;
                }
            }
        }

)GLSL" R"GLSL(
        vec4 lp4 = vec4(lp, 1.0);
        mp = vec3(dot(r0, lp4), dot(r1, lp4), dot(r2, lp4));

)GLSL")
        + R"GLSL(        vec3 c0 = vec3(r0.x, r1.x, r2.x);
        vec3 c1 = vec3(r0.y, r1.y, r2.y);
        vec3 c2 = vec3(r0.z, r1.z, r2.z);
        vec3 n0 = cross(c1, c2);
        vec3 n1 = cross(c2, c0);
        vec3 n2 = cross(c0, c1);
        float det = dot(c0, n0);
        if (abs(det) > 1e-10) {
            mn = normalize((n0 * ln.x + n1 * ln.y + n2 * ln.z) * sign(det));
        }
    }

)GLSL" R"GLSL(
    // Issue #298: Smoothed dynamic head tilt toward 53-deg overhead camera on S/SE/SW facings.
    // Issue #369: slope ants carry body pitch in i_animScale.w, so their head pitch rides in the tilt flag (2.0 + pitch).
    bool bodyTilt = (i_teamMeta.z < -0.5 || i_teamMeta.z > 1.5);
    float hp = bodyTilt ? ((i_teamMeta.z > 1.5) ? (i_teamMeta.z - 2.0) : 0.0) : i_animScale.w;
    if (u_jelloWobble.w < 0.01 && (a_meta.w & 16u) != 0u && abs(hp) > 0.0005) {
        float ch = cos(hp);
        float sh = sin(hp);
        vec3 dp = mp - u_headPivot;
        mp = u_headPivot + vec3(dp.x, dp.y * ch + dp.z * sh, -dp.y * sh + dp.z * ch);
        mn = vec3(mn.x, mn.y * ch + mn.z * sh, -mn.y * sh + mn.z * ch);
    }

    if (u_jelloWobble.w < 0.01 && bodyTilt) {
        float pitchRad = i_animScale.w;
        float rollRad = i_teamMeta.w;
        float cr = cos(rollRad);
        float sr = sin(rollRad);
        mp = vec3(mp.x * cr - mp.y * sr, mp.x * sr + mp.y * cr, mp.z);
        mn = vec3(mn.x * cr - mn.y * sr, mn.x * sr + mn.y * cr, mn.z);
        float cp = cos(pitchRad);
        float sp = sin(pitchRad);
        mp = vec3(mp.x, mp.y * cp + mp.z * sp, -mp.y * sp + mp.z * cp);
        mn = vec3(mn.x, mn.y * cp + mn.z * sp, -mn.y * sp + mn.z * cp);
    }

    float cs = cos(i_posYaw.w);
    float sn = sin(i_posYaw.w);
    float sc = i_animScale.z;
    vec3 rotP = vec3(mp.x * cs + mp.z * sn, mp.y, -mp.x * sn + mp.z * cs) * sc;
    vec3 rotN = normalize(vec3(mn.x * cs + mn.z * sn, mn.y, -mn.x * sn + mn.z * cs));

    vec3 wp = i_posYaw.xyz + rotP;
    v_worldPos = wp;
    v_worldNormal = rotN;
#ifndef ANTS_WEBGL
    v_eyeNormal = a_normal;
    v_localPos = a_pos;
    v_instBaseY = i_posYaw.y;
#endif
    v_color = a_color;
    v_uv = a_uv;
    v_teamSlot = a_meta.y;
    v_matIdx = a_meta.z;
    v_flags = a_meta.w;
    v_teamId = i_teamMeta.x;
    v_allowUnderwater = i_teamMeta.y;
    v_fogExempt = i_teamMeta.z;
#ifdef PBR_CLIP_UNDERWATER
    gl_ClipDistance[0] = (i_teamMeta.y < 0.5) ? (wp.y + 0.24) : 1.0;
#endif
    gl_Position = u_viewProj * vec4(wp, 1.0);
}
)GLSL";
    return source.c_str();
}

const char* pbrInstancedFs() {
    static const std::string source = std::string(R"GLSL(
#if defined(ANTS_WEBGL)
#define PBR_MP mediump
#else
#define PBR_MP
#endif
const float PI = 3.14159265359;

layout(std140) uniform TeamColorBlock {
    vec4 u_teamColors[8]; // 0..3 = chitin_team (Green/Red/Blue/Black), 4..7 = chitin_dark
};

layout(std140) uniform MaterialBlock {
    vec4 u_matBase[64];      // linear rgb + alpha
    vec4 u_matPbr[64];       // metallic, roughness, normalScale, matKind
    vec4 u_matEmissive[64];  // linear emissive rgb, hasNormalTex (0/1)
    vec4 u_matTexLayers[64]; // baseLayer, normalLayer, mrLayer, unused
};

in vec3 v_worldPos;
in vec3 v_worldNormal;
uniform int u_hyperrealism; // 0 standard, 1 linear HDR scene, 2 direct sRGB showcase
#ifndef ANTS_WEBGL
in vec3 v_eyeNormal;
in vec3 v_localPos;
in float v_instBaseY;
uniform float u_waterY;
uniform sampler2D u_hdriTex;
uniform sampler2DArray u_photoAlbedoArr;
uniform sampler2DArray u_photoNormalArr;
uniform sampler2DArray u_photoRhArr;
uniform sampler2D u_pbrNoiseTex;
uniform int u_hasHdri;
uniform int u_hasPhotoTex;
uniform int u_hasChitinTex;
uniform int u_hasNoiseTex;
uniform vec4 u_glows[8];
uniform vec3 u_glowColors[8];
uniform int u_glowCount;
#endif
uniform float u_time;
in vec4 v_color;
in vec2 v_uv;
flat in uint v_teamSlot;
flat in uint v_matIdx;
flat in uint v_flags;
in float v_teamId;
in float v_allowUnderwater;
in float v_fogExempt;

uniform vec3 u_cameraPos;
uniform vec3 u_viewDir;
uniform vec3 u_keyDir;
uniform vec3 u_fillDir;
uniform vec3 u_rimDir;
uniform vec3 u_skyColor;
uniform vec3 u_groundColor;
uniform vec3 u_keyColor;
uniform vec3 u_fillColor;
uniform vec3 u_rimColor;
uniform vec3 u_envKeyTint;
uniform vec3 u_envFillTint;
uniform vec3 u_envRimTint;
uniform vec3 u_spotParams;
uniform vec4 u_lightMix;
uniform float u_rimBoost;
uniform float u_shadowTexel;
uniform float u_shadowStrength;
uniform float u_shadowSoftness;
uniform int u_isOrtho;
uniform int u_useShadowMap;
uniform int u_quality;
uniform int u_fogEnabled;
uniform vec2 u_mapSize;
uniform vec4 u_flyoverFog;
uniform vec3 u_flyoverFogDist;
uniform vec4 u_stormParams;
uniform vec4 u_snowParams;
uniform mat4 u_lightViewProj;
uniform sampler2DArray u_baseArray;
uniform sampler2DArray u_normalArray;
uniform sampler2DArray u_mrArray;
uniform sampler2DShadow u_shadowMap;
uniform sampler2D u_fogTex;
#if defined(ANTS_WEBGL)
uniform sampler2DShadow u_shadowDynMap;
uniform float u_shadowDynTexel;
uniform int u_useShadowDynMap;
#endif
out vec4 fragColor;

)GLSL")
        + kWebShadowPcf
        + R"GLSL(// Deterministic noise-free weighted PCF over hardware 2x2 bilinear depth compare (sampler2DShadow + GL_LINEAR).
float samplePbrShadow(vec3 wp, vec3 N, vec3 L) {
    float softRaw = max(u_shadowSoftness, 1.0);
    float stepF = 0.0;
    float extraSpan = 0.0;
    if (u_quality == 1) {
        stepF = clamp(softRaw, 1.0, 1.75);
        extraSpan = max(stepF - 1.0, 0.0) * 0.70;
    } else if (u_quality == 2) {
        stepF = clamp(softRaw * 0.72, 0.75, 1.50);
        extraSpan = max(stepF - 0.75, 0.0);
    } else if (u_quality >= 3) {
        stepF = clamp(softRaw * 0.65, 0.70, 1.35);
        extraSpan = max(stepF - 0.70, 0.0) * 1.35;
    }
    vec4 lp = u_lightViewProj * vec4(wp + N * (0.028 + 0.012 * extraSpan), 1.0);
    vec3 proj = lp.xyz / lp.w * 0.5 + 0.5;
)GLSL" R"GLSL(    if (proj.x <= 0.002 || proj.x >= 0.998 || proj.y <= 0.002 || proj.y >= 0.998 || proj.z >= 0.999) return 1.0;
    float bias = max(0.00060 * (1.0 - max(dot(N, L), 0.0)), 0.00032) + 0.00014 * extraSpan;
    float z = proj.z - bias;
#if defined(ANTS_WEBGL)
    float staticSh = 1.0;
    if (u_quality <= 0) {
        staticSh = texture(u_shadowMap, vec3(proj.xy, z));
    } else if (u_quality <= 2) {
        staticSh = shadowPcf3(u_shadowMap, proj.xy, z, u_shadowTexel);
    } else {
        staticSh = shadowPcf5(u_shadowMap, proj.xy, z, u_shadowTexel);
    }
    if (u_useShadowDynMap == 0) return staticSh;
    float zDyn = proj.z - (max(0.00085 * (1.0 - max(dot(N, L), 0.0)), 0.00050) + 0.00014 * extraSpan);
    float dynSh = u_quality <= 0
        ? texture(u_shadowDynMap, vec3(proj.xy, zDyn))
        : shadowPcf3(u_shadowDynMap, proj.xy, zDyn, u_shadowDynTexel);
    return min(staticSh, dynSh);
#else
)GLSL" R"GLSL(    if (u_quality <= 0) {
        return texture(u_shadowMap, vec3(proj.xy, z));
    }
    if (u_quality == 1) {
        float s = u_shadowTexel * stepF;
)GLSL" R"GLSL(
        float vis = texture(u_shadowMap, vec3(proj.xy + vec2( 0.65,  0.25) * s, z))
                  + texture(u_shadowMap, vec3(proj.xy + vec2(-0.65, -0.25) * s, z))
                  + texture(u_shadowMap, vec3(proj.xy + vec2(-0.25,  0.65) * s, z))
                  + texture(u_shadowMap, vec3(proj.xy + vec2( 0.25, -0.65) * s, z));
        return vis * 0.25;
    }
    // Desktop High/Ultra: Castano 9-tap bilinear-weighted PCF (5x5 smooth B-spline footprint in 9 taps vs 16 taps).
    float sStep = clamp(stepF, 0.85, 1.35);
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
    float vis = uw0 * vw0 * texture(u_shadowMap, vec3(proj.xy + vec2(u0, v0), z))
              + uw1 * vw0 * texture(u_shadowMap, vec3(proj.xy + vec2(u1, v0), z))
              + uw2 * vw0 * texture(u_shadowMap, vec3(proj.xy + vec2(u2, v0), z))
              + uw0 * vw1 * texture(u_shadowMap, vec3(proj.xy + vec2(u0, v1), z))
              + uw1 * vw1 * texture(u_shadowMap, vec3(proj.xy + vec2(u1, v1), z))
              + uw2 * vw1 * texture(u_shadowMap, vec3(proj.xy + vec2(u2, v1), z))
              + uw0 * vw2 * texture(u_shadowMap, vec3(proj.xy + vec2(u0, v2), z))
              + uw1 * vw2 * texture(u_shadowMap, vec3(proj.xy + vec2(u1, v2), z))
              + uw2 * vw2 * texture(u_shadowMap, vec3(proj.xy + vec2(u2, v2), z));
    return vis * (1.0 / 144.0);
#endif
}
)GLSL" R"GLSL(
vec3 applyNormalMap(vec3 N, vec3 pos, vec2 uv, float normLayer, float normScale, out float slope) {
    vec3 mapN = texture(u_normalArray, vec3(uv, normLayer)).xyz * 2.0 - 1.0;
    vec2 scaledXY = mapN.xy * normScale;
    slope = length(scaledXY);
    mapN = normalize(vec3(scaledXY, max(mapN.z, 1e-4)));
    vec3 dp1 = dFdx(pos), dp2 = dFdy(pos);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    float dpMax2 = max(dot(dp1, dp1), dot(dp2, dp2));
)GLSL" R"GLSL(
    float uvMax2 = max(dot(duv1, duv1), dot(duv2, duv2));
    if (dpMax2 < 1e-30 || uvMax2 < 1e-30) return N;
    float dpScale = inversesqrt(dpMax2), uvScale = inversesqrt(uvMax2);
    dp1 *= dpScale; dp2 *= dpScale;
    duv1 *= uvScale; duv2 *= uvScale;
    vec3 dp2perp = cross(dp2, N), dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float tLen2 = dot(T, T), bLen2 = dot(B, B);
    if (tLen2 < 1e-12 && bLen2 < 1e-12) return N;
    vec3 Tn = tLen2 >= 1e-12 ? T * inversesqrt(tLen2) : normalize(cross(N, B));
    vec3 Bn = bLen2 >= 1e-12 ? B * inversesqrt(bLen2) : normalize(cross(T, N));
    return normalize(mat3(Tn, Bn, N) * mapN);
}

float D_GGX(float NoH, float a) {
    float a2 = a * a;
    float d = (NoH * NoH) * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d + 1e-6);
}
float G_Smith(float NoV, float NoL, float r) {
    float k = ((r + 1.0) * (r + 1.0)) / 8.0;
    return (NoV / (NoV * (1.0 - k) + k + 1e-6)) * (NoL / (NoL * (1.0 - k) + k + 1e-6));
}
float pow5(float x) {
    float c = clamp(x, 0.0, 1.0);
    float c2 = c * c;
    return c2 * c2 * c;
}
vec3 F_Schlick(float c, vec3 F0) {
    return F0 + (1.0 - F0) * pow5(1.0 - c);
}

)GLSL" R"GLSL(
vec3 studioEnv(vec3 R, float rough) {
    float sharp = (1.0 - rough) * (1.0 - rough);
    float upT = clamp(R.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 darkGround = u_groundColor * mix(0.56, 0.30, sharp);
    vec3 skyBand = u_skyColor * mix(1.08, 1.04, sharp);
    vec3 env = mix(darkGround, skyBand, smoothstep(mix(0.14, 0.30, sharp), mix(0.84, 0.68, sharp), upT));
    if (u_quality <= 0) {
        float keyDotR = max(dot(R, u_keyDir), 0.0);
        float k2 = keyDotR * keyDotR;
        float k8 = k2 * k2 * k2 * k2;
        float keySoft = smoothstep(0.66, 0.96, keyDotR) * 1.15 + k8 * k8 * 1.35 * sharp;
        float rimDotR = max(dot(R, u_rimDir), 0.0);
        float rimSoft = smoothstep(0.68, 0.95, rimDotR) * 0.52;
        float bandGlow = smoothstep(0.42, 0.88, R.y) * (0.34 + 0.48 * sharp);
        return env + u_envKeyTint * (keySoft * sharp + bandGlow * 0.65)
                   + u_envFillTint * (bandGlow * 0.22)
                   + u_envRimTint * rimSoft * sharp;
    }
    float horizonTrough = exp(-abs(R.y + 0.08) * mix(4.0, 10.0, sharp));
    env *= (1.0 - horizonTrough * 0.34 * sharp);
    float glintExp = mix(18.0, 260.0, sharp);
    float stripeA = exp(-pow((R.y - 0.58) * 5.2, 2.0)) * smoothstep(-0.2, 0.85, R.x * 0.7 - R.z * 0.7) * 0.72;
    float stripeB = exp(-pow((R.y - 0.84) * 6.0, 2.0)) * 0.55;
    float keySoft = smoothstep(0.66, 0.96, dot(R, u_keyDir)) * 1.15 + pow(max(dot(R, u_keyDir), 0.0), glintExp) * 1.65 * sharp;
    float fillStrip = smoothstep(0.72, 0.96, dot(R, u_fillDir)) * 0.36;
)GLSL"
        + R"GLSL(    float rimSoft = smoothstep(0.68, 0.95, dot(R, u_rimDir)) * 0.52 + pow(max(dot(R, u_rimDir), 0.0), glintExp * 0.7) * 0.62 * sharp;
    return env + u_envKeyTint * (keySoft * sharp + (stripeA + stripeB) * (0.28 + 0.58 * sharp))
)GLSL" R"GLSL(
               + u_envFillTint * (fillStrip * sharp + stripeB * 0.24)
               + u_envRimTint * rimSoft * sharp;
}

vec3 evalLight(vec3 L, vec3 lCol, vec3 N, vec3 V, vec3 albedo, float met, float rough,
               vec3 F0, float coatW, float coatRough, vec3 coatTint, inout vec3 specAcc) {
    float NoL = max(dot(N, L), 0.0);
    if (NoL <= 0.0) return vec3(0.0);
    vec3 H = normalize(V + L);
    float NoV = max(dot(N, V), 1e-4);
    float NoH = max(dot(N, H), 0.0);
    float HoV = max(dot(H, V), 0.0);
    vec3 F = F_Schlick(HoV, F0);
    vec3 spec = (D_GGX(NoH, max(rough * rough, 0.032)) * G_Smith(NoV, NoL, rough) * F) / (4.0 * NoV * NoL + 1e-4);
    vec3 diff = (vec3(1.0) - F) * (1.0 - met) * albedo / PI;
    float coat = 0.0;
    if (coatW > 0.005) {
        float coatA = max(coatRough * coatRough, 0.018);
        coat = coatW * (D_GGX(NoH, coatA) * G_Smith(NoV, NoL, coatRough) * (0.04 + 0.96 * pow5(1.0 - HoV))) / (4.0 * NoV * NoL + 1e-4);
    }
    vec3 specTerm = (spec + coatTint * coat) * lCol * NoL;
    specAcc += specTerm;
    return diff * lCol * NoL + specTerm;
}

vec3 evalDiffuseFill(vec3 L, vec3 lCol, vec3 N, vec3 albedo, float met) {
    float NoL = max(dot(N, L), 0.0);
    return albedo * ((1.0 - met) * (1.0 / PI) * NoL) * lCol;
}

vec3 acesFilm(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
vec3 linearToSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

)GLSL"
#include "shaders_3d_soil.inc"
R"GLSL(
float hash31(vec3 p) {
    vec3 q = fract(p * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}
float vnoise3(vec3 p) {
)GLSL" R"GLSL(
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
#ifndef ANTS_WEBGL
    if (u_hasNoiseTex != 0) {
        vec2 uv = (i.xy + vec2(37.0, 17.0) * i.z) + f.xy;
        vec2 rg = textureLod(u_pbrNoiseTex, (uv + 0.5) * (1.0 / 256.0), 0.0).rg;
        return mix(rg.x, rg.y, f.z);
    }
#endif
    float n00 = mix(hash31(i), hash31(i + vec3(1.0, 0.0, 0.0)), f.x);
    float n10 = mix(hash31(i + vec3(0.0, 1.0, 0.0)), hash31(i + vec3(1.0, 1.0, 0.0)), f.x);
    float n01 = mix(hash31(i + vec3(0.0, 0.0, 1.0)), hash31(i + vec3(1.0, 0.0, 1.0)), f.x);
    float n11 = mix(hash31(i + vec3(0.0, 1.0, 1.0)), hash31(i + vec3(1.0, 1.0, 1.0)), f.x);
    return mix(mix(n00, n10, f.y), mix(n01, n11, f.y), f.z);
}
)GLSL" R"GLSL(
#ifndef ANTS_WEBGL
vec3 hyperGardenEnv(vec3 R, float rough) {
    float blur = rough * rough;
    if (u_hasHdri != 0) {
        vec3 d = normalize(R);
        float u = atan(d.z, d.x) * 0.15915494 + 0.5;
        float v = acos(clamp(d.y, -1.0, 1.0)) * 0.31830989;
        float lod = clamp(rough * 6.4, 0.45, 6.4);
        vec3 hdri = textureLod(u_hdriTex, vec2(u, v), lod).rgb;
        // Soft highlight knee + crisp ~5800K natural outdoor sky balance.
        hdri = (hdri / (vec3(1.0) + hdri * 0.22)) * vec3(0.98, 0.99, 1.02);
        // Unified Rose Garden foliage ring + natural earthy soil ground-plane IBL for side/downward reflections!
        vec3 skyEnv = hdri * 0.96;
        float foliageRing = smoothstep(-0.08, 0.06, d.y) * (1.0 - smoothstep(0.14, 0.38, d.y));
        if (foliageRing > 0.005) {
            vec3 gardenRing = mix(vec3(0.14, 0.22, 0.12), vec3(0.30, 0.30, 0.22), vnoise3(d * 4.5));
            skyEnv = mix(skyEnv, mix(hdri * 0.65, gardenRing, 0.52), foliageRing * (0.68 - 0.32 * blur));
        }
        float earthW = smoothstep(0.14, -0.26, d.y);
        if (earthW > 0.005) {
            vec3 earthBounce = vec3(0.32, 0.27, 0.21) * (0.82 + 0.28 * vnoise3(d * 3.5));
            return mix(skyEnv, mix(hdri * 0.32, earthBounce, 0.82), earthW);
        }
        return skyEnv;
    }
    vec3 env = mix(vec3(1.18,0.96,0.68), vec3(0.42,0.74,1.26), smoothstep(-0.04,0.88,R.y));
    if (R.y < 0.0)
        env = mix(env, vec3(0.34,0.22,0.13) * (0.82 + 0.30*vnoise3(R*3.2)), smoothstep(0.0,0.28,-R.y));
    if (R.y > -0.02 && R.y < 0.42) {
        float ring = smoothstep(-0.02,0.08,R.y) * (1.0-smoothstep(0.18,0.42,R.y));
        float foliage = 0.65*vnoise3(R*3.2) + 0.35*vnoise3(R*6.5);
        vec3 garden = mix(vec3(0.16,0.28,0.12), vec3(0.62,0.68,0.34), smoothstep(0.20,0.80,foliage));
        env = mix(env, garden, ring*(0.62 - 0.36*blur));
    }
    float sun = pow(max(dot(R,u_keyDir),0.0), 1.0/(0.026+blur*0.36));
    float windowLight = pow(max(dot(R,normalize(vec3(-0.44,0.76,0.48))),0.0), 1.0/(0.052+blur*0.44));
    return env + (vec3(3.4,2.65,1.75)*sun + vec3(1.25,1.65,2.25)*windowLight)/(1.0+blur*12.0);
}

float cuticle(vec3 p) {
    float dome = smoothstep(0.16,0.84,vnoise3(p * 14.0));
    return 0.76*dome + 0.24*smoothstep(0.20,0.80,vnoise3(p * 28.0));
}

vec3 grainNormal(vec3 p, vec3 n, float height, float strength) {
    vec3 dPdx = dFdx(p);
    vec3 dPdy = dFdy(p);
    float dHdx = dFdx(height);
    float dHdy = dFdy(height);
    vec3 r1 = cross(dPdy, n);
    vec3 r2 = cross(n, dPdx);
    float det = dot(dPdx, r1);
    if (abs(det) < 1e-10) return n;
    vec3 pert = (sign(det) * (dHdx * r1 + dHdy * r2)) / max(abs(det), 1e-5);
    float pLen = length(pert);
    if (pLen > 45.0) pert *= 45.0 / pLen;
    return normalize(n - strength * pert);
}

// Air to wax/cornea, IOR 1.5. Bound the peak to keep subpixel glints stable in FP16.
vec3 coatLight(vec3 L, vec3 color, vec3 N, vec3 V, float roughness) {
    float nl = max(dot(N,L),0.0);
    if (nl <= 0.0) return vec3(0.0);
    vec3 H = normalize(L+V);
    float nv = max(dot(N,V),0.0001);
    float nh = clamp(dot(N,H),0.0,1.0);
    float a = roughness*roughness;
    float d = (1.0-nh*nh)+nh*nh*a*a;
    float distribution = a*a/max(PI*d*d,1e-14);
    float fresnel = 0.04+0.96*pow5(1.0-dot(H,V));
    return color*min(4.8,distribution*G_Smith(nv,nl,roughness)*fresnel/(4.0*nv));
}

vec3 amberIris(vec3 normal) {
    vec2 q = normalize(normal).xy;
    float r = clamp(length(q)*1.16,0.0,1.0);
    float a = atan(q.y,q.x+0.000001);
    float fiber = 0.5+0.32*sin(73.0*a+3.0*r)+0.18*sin(139.0*a-6.0*r);
    vec3 iris = mix(vec3(0.061,0.014,0.004),vec3(0.83,0.35,0.046),fiber*(1.0-0.52*r));
    return mix(iris,vec3(0.016,0.006,0.002),smoothstep(0.81,0.91,r));
}
#endif
)GLSL" R"GLSL(
float fbm3(vec3 p) { return vnoise3(p) * 0.65 + vnoise3(p * 2.13 + vec3(13.7, 7.1, 4.3)) * 0.35; }
)GLSL"
        + R"GLSL(float sampleItemFog(vec2 xz) {
    return texture(u_fogTex, clamp(xz / u_mapSize, vec2(0.001), vec2(0.999))).r;
}

void main() {
#ifndef PBR_NO_DISCARD
    if (v_allowUnderwater < 0.5 && v_worldPos.y < (u_hyperrealism != 0 ? -0.24 : -0.035)) discard;
#endif

    vec2 fogSt = vec2(1.0, 1.0);
#ifndef PBR_NO_DISCARD
    if (u_fogEnabled != 0 && v_fogExempt < 0.95) {
        vec2 xz = v_worldPos.xz;
        float rawFog = sampleItemFog(xz);
        if (v_fogExempt <= 0.05) {
            fogSt = vec2(smoothstep(0.08, 0.38, rawFog), smoothstep(0.60, 0.90, rawFog));
            if (fogSt.x < 0.005) discard;
        } else {
            // CPU discovery keeps the mesh whole. Feather only its lighting without dimming active interiors.
            vec2 d = vec2(0.50, 0.0);
            float smoothRaw = 0.40 * rawFog + 0.15 * (sampleItemFog(xz + d) + sampleItemFog(xz - d)
                                                      + sampleItemFog(xz + d.yx) + sampleItemFog(xz - d.yx));
            float effRaw = max(rawFog, smoothRaw);
            float objActive = clamp((v_fogExempt - 0.25) / 0.50, 0.0, 1.0);
            float localExplored = smoothstep(0.04, 0.44, effRaw);
            float localActive = smoothstep(0.56, 0.92, effRaw);
            fogSt.x = mix(0.64, 1.0, localExplored);
            fogSt.y = objActive <= 0.001 ? 0.0 : mix(objActive * 0.22, 1.0, localActive);
        }
    }
#endif

    int mi = clamp(int(v_matIdx), 0, 63);
    vec4 matBase = u_matBase[mi];
    vec4 matPbr = u_matPbr[mi];
    vec4 matEmis = u_matEmissive[mi];
    vec4 matLayers = u_matTexLayers[mi];

    PBR_MP vec3 baseCol = matBase.rgb;
    int tid = clamp(int(floor(v_teamId + 0.5)), 0, 3);
    if (v_teamSlot == 1u) {
        PBR_MP vec3 tc = u_teamColors[tid].rgb;
        PBR_MP float tLuma = dot(tc, vec3(0.2126, 0.7152, 0.0722));
        baseCol = mix(vec3(tLuma), tc, 0.88);
    } else if (v_teamSlot == 2u) {
        PBR_MP vec3 tc = u_teamColors[4 + tid].rgb;
        PBR_MP float tLuma = dot(tc, vec3(0.2126, 0.7152, 0.0722));
        baseCol = mix(vec3(tLuma), tc, 0.96);
    } else if (v_teamSlot == 3u && u_teamColors[tid].a > 0.5) {
        // Custom-colored anthill waving pennant flag & team trim accents
        PBR_MP vec3 tc = u_teamColors[tid].rgb;
)GLSL"
        + R"GLSL(        PBR_MP float tLuma = dot(tc, vec3(0.2126, 0.7152, 0.0722));
        baseCol = mix(vec3(tLuma), tc, 0.94);
    } else if (v_teamSlot == 4u && u_teamColors[tid].a > 0.5) {
        // Custom-colored anthill sculpted clay mound: neutralize classic soil tint, then harmonize with colony hue
        PBR_MP vec3 tc = u_teamColors[tid].rgb;
        PBR_MP float soilLuma = clamp(dot(baseCol, vec3(0.2126, 0.7152, 0.0722)), 0.16, 0.52);
        PBR_MP vec3 neutralEarth = vec3(soilLuma * 1.10, soilLuma * 0.94, soilLuma * 0.80);
        PBR_MP vec3 colonyEarth = clamp(tc * 0.78 + vec3(0.055), vec3(0.03), vec3(0.95));
        baseCol = mix(neutralEarth, colonyEarth, 0.44);
    }
    PBR_MP float alpha = matBase.a;
    PBR_MP float metallic = matPbr.x;
    PBR_MP float roughness = matPbr.y;
    float normScale = matPbr.z;
)GLSL" R"GLSL(
    int matKind = int(floor(matPbr.w + 0.5));
    bool sunbeam = (v_flags & 64u) != 0u;
    bool luminous = matKind == 10 && alpha < 0.99;
    if (u_hyperrealism == 0 && matKind >= 7) matKind = 1;
    int hasNorm = (matEmis.w > 0.5 && (v_flags & 1u) != 0u) ? 1 : 0;

    vec3 N = normalize(v_worldNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 N_geo = N;
    float normSlope = 0.0;
    if (u_quality >= 1 && hasNorm == 1 && normScale > 0.0) {
        N = applyNormalMap(N, v_worldPos, v_uv, matLayers.y, normScale, normSlope);
    }

    float stoneGrain = 0.5, stoneFine = 0.5;
#if defined(ANTS_WEBGL)
    bool doProcNoise = false;
#else
    bool doProcNoise = (u_quality >= 2);
#endif
    if (doProcNoise && matKind == 5) {
        stoneGrain = fbm3(v_worldPos * 16.0);
        stoneFine = vnoise3(v_worldPos * 48.0);
#ifndef ANTS_WEBGL
        float pert = mix(0.0085, 0.0038, 1.0 - smoothstep(0.38, 0.72, roughness));
        N = grainNormal(v_worldPos, N, stoneGrain, pert);
#else
        float g0 = vnoise3(v_worldPos * 22.0);
        float gx = vnoise3(v_worldPos * 22.0 + vec3(0.02, 0.0, 0.0)) - g0;
        float gz = vnoise3(v_worldPos * 22.0 + vec3(0.0, 0.0, 0.02)) - g0;
        float pert = mix(0.32, 0.14, 1.0 - smoothstep(0.38, 0.72, roughness));
        N = normalize(N + vec3(-gx, 0.0, -gz) * pert);
#endif
    } else if (doProcNoise && matKind == 6) {
        float r0 = vnoise3(v_worldPos * 24.0);
#ifndef ANTS_WEBGL
        N = grainNormal(v_worldPos, N, r0, 0.0022);
#else
        float ripX = vnoise3(v_worldPos * 24.0 + vec3(0.02, 0.0, 0.0)) - r0;
        float ripZ = vnoise3(v_worldPos * 24.0 + vec3(0.0, 0.0, 0.02)) - r0;
)GLSL" R"GLSL(
        N = normalize(N + vec3(-ripX, 0.0, -ripZ) * 0.075);
#endif
    }
    vec3 V = (u_isOrtho != 0) ? normalize(u_viewDir) : normalize(u_cameraPos - v_worldPos);

    PBR_MP vec4 baseSample = texture(u_baseArray, vec3(v_uv, matLayers.x));
    PBR_MP vec4 mrSample = texture(u_mrArray, vec3(v_uv, matLayers.z));
    PBR_MP float rough = clamp(roughness * mrSample.g, 0.04, 0.98);
    PBR_MP float met = clamp(metallic * mrSample.b, 0.0, 1.0);
    if (doProcNoise && matKind == 5) {
        rough = clamp(rough + (stoneGrain - 0.5) * 0.14 + (stoneFine - 0.5) * 0.08, 0.46, 0.96);
    } else if (doProcNoise && matKind == 4) {
        rough = clamp(rough + (vnoise3(v_worldPos * 42.0) - 0.5) * 0.10, 0.12, 0.96);
    }

    float microCav = 1.0;
    if (hasNorm == 1) {
        float pitDepth = smoothstep(0.56, 0.96, mrSample.g);
        microCav = clamp(1.0 - (pitDepth * 0.58 + clamp(normSlope, 0.0, 1.0) * 0.56) * mix(0.22, 0.05, met), 0.74, 1.0);
    }
    if (doProcNoise && matKind == 5) {
        microCav *= mix(0.86, 1.08, stoneGrain) * mix(0.93, 1.06, stoneFine);
    } else if (doProcNoise && matKind == 4) {
        microCav *= mix(0.92, 1.05, vnoise3(v_worldPos * 32.0));
    }

    PBR_MP vec3 bakedCol = clamp(v_color.rgb, 0.0, 1.0);
    PBR_MP float vMax = max(max(bakedCol.r, bakedCol.g), bakedCol.b);
    PBR_MP float vMin = min(min(bakedCol.r, bakedCol.g), bakedCol.b);
    PBR_MP float isGrayAo = smoothstep(0.014, 0.003, vMax - vMin) * smoothstep(0.40, 0.46, vMax);
    PBR_MP vec3 vChroma = vMax > 1e-4 ? (bakedCol / vMax) : vec3(1.0);
    PBR_MP vec3 vAlbedoMul = mix(bakedCol, vChroma, isGrayAo);
    PBR_MP vec3 albedo = max(baseCol * baseSample.rgb * vAlbedoMul * microCav, 0.0);
)GLSL" R"GLSL(
#ifdef PBR_HYPER_ONLY
    // Out-of-focus flyover geometry retains textured diffuse and shadowing.
    // Coat, microstructure and transmission are subpixel beyond the focal band.
    if (u_flyoverFog.a > 0.0 && alpha >= 0.99 && !sunbeam) {
        float dist = length(v_worldPos-u_cameraPos);
        if (dist > 20.0) {
            float ndl = max(dot(N,u_keyDir),0.0);
            float vis = u_useShadowMap != 0 && ndl > 0.0 ? samplePbrShadow(v_worldPos,N,u_keyDir) : 1.0;
            vec3 diff = u_skyColor*0.35+u_keyColor*ndl*mix(1.0-u_shadowStrength,1.0,vis)*0.32;
            float mist = smoothstep(u_flyoverFogDist.x,u_flyoverFogDist.y,dist)*0.86;
            vec2 edge = min(v_worldPos.xz,u_mapSize-v_worldPos.xz);
            mist = max(mist,1.0-smoothstep(0.15,u_flyoverFogDist.z,min(edge.x,edge.y)));
            fragColor = vec4(mix(albedo*diff,u_flyoverFog.rgb,mist),1.0);
            return;
        }
    }
#endif
)GLSL"
        + R"GLSL(    bool isWinterFurJacket = ((v_flags & 4u) != 0u) && (matKind == 4);
    bool isWinterShearling = isWinterFurJacket && (matPbr.y > 0.93);
    bool isRainPoncho = ((v_flags & 8u) != 0u) && (matKind != 0);

    float coatW = matKind == 1 ? 0.46 * (1.0 - smoothstep(0.16, 0.46, rough))
                : (matKind == 2 ? 0.31 : (matKind == 3 ? 0.14 : (matKind == 6 ? 0.68 : 0.0)));
    float coatR = matKind == 2 ? 0.21 : (matKind == 3 ? 0.36 : (matKind == 6 ? 0.085 : 0.13));
    if (u_stormParams.x > 0.001 && !isRainPoncho) {
        float wetUp = smoothstep(-0.10, 0.65, N.y) * clamp(u_stormParams.x, 0.0, 1.0);
        rough = mix(rough, max(0.14, rough * 0.72), wetUp * 0.75);
        coatW = max(coatW, wetUp * 0.36);
        coatR = min(coatR, 0.16);
    }
    if (u_snowParams.x > 0.001 && v_teamSlot == 0u && matKind != 2 && (v_flags & 12u) == 0u && alpha >= 0.95) {
        // Crisp winter frost dusting strictly on upward-facing non-team prop surfaces (zero washout on ant chitin or weather outfits)
        float upGeo = normalize(v_worldNormal).y;
        if (upGeo > 0.55) {
            float sCov = clamp(u_snowParams.x, 0.0, 1.0);
            float frostN = vnoise3(v_worldPos * 6.5 + vec3(2.3, 1.1, 4.7));
            float snowCap = smoothstep(0.55, 0.86, upGeo + (frostN - 0.5) * 0.18) *
                            smoothstep(0.18, 0.82, frostN + 0.24) * sCov;
            vec3 frostCol = mix(vec3(0.68, 0.78, 0.90), vec3(0.88, 0.93, 0.98), frostN);
            albedo = mix(albedo, frostCol, snowCap * 0.72);
            rough = mix(rough, 0.62, snowCap * 0.75);
            met = mix(met, 0.0, snowCap * 0.85);
            coatW = max(coatW, snowCap * 0.16);
            coatR = mix(coatR, 0.28, snowCap * 0.60);
)GLSL" R"GLSL(
        }
    }
    float metalPol = (matKind == 0) ? smoothstep(0.50, 0.82, met) * (1.0 - smoothstep(0.26, 0.56, rough)) : 0.0;
    if (metalPol > 0.001) {
        coatW = max(coatW, 0.24 * metalPol);
        coatR = min(coatR, 0.18);
    }
    if (isRainPoncho) {
        // Classic fisherman's matte-satin waterproof rain poncho (gentle damp sheen only, zero vinyl glare)
        float rainWetUp = smoothstep(0.05, 0.75, N.y) * clamp(u_stormParams.x, 0.0, 1.0);
        rough = clamp(mix(0.62, 0.74, mrSample.g) - 0.04 * rainWetUp, 0.58, 0.76);
        met = 0.0;
        coatW = 0.04 + 0.06 * rainWetUp;
        coatR = 0.46;
    } else if (isWinterFurJacket) {
        // Cozy ultra-matte warm fur jacket & plush shearling collar/trim (zero plastic/wet sheen)
        rough = isWinterShearling
            ? clamp(mix(0.94, 0.98, mrSample.g), 0.94, 0.98)
            : clamp(mix(0.88, 0.95, mrSample.g), 0.88, 0.96);
        met = 0.0;
        coatW = 0.0;
    }
)GLSL" R"GLSL(
    vec3 N_coat = N;
#ifndef ANTS_WEBGL
    if (u_hyperrealism != 0) {
        float edge = 1.0-clamp(dot(N,V),0.0,1.0);
        if (matKind == 2 || matKind == 5 || matKind == 4) {
            float grain = cuticle(v_worldPos);
            float strength = matKind == 2 ? 0.0014 : (matKind == 5 ? 0.0036 : 0.0014);
            N = grainNormal(v_worldPos,N,grain,strength);
            rough = clamp(rough+(grain-0.5)*(matKind == 2 ? 0.10 : 0.06),0.10,0.98);
            float trough = mix(0.92,1.02,smoothstep(0.14,0.78,grain));
            microCav *= trough;
            albedo *= trough;
            if (matKind == 2) {
                // Phase 5.2: Dirty Backyard Ant Grit, Organic Chitin Weathering & Earthier Natural Team Palette (#863).
                float cLuma = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
                albedo = mix(vec3(cLuma), albedo, 0.86) * 0.94;
                rough = clamp(mix(rough, 0.66, 0.74), 0.50, 0.84);
                // 3D high-frequency chitin micro-pitting, dust specks & scuff roughness breakup (zero toy-plastic highlights!).
                float gritFine = vnoise3(v_localPos * 46.0 + vec3(2.3, 5.7, 1.9));
                float gritSpeck = smoothstep(0.68, 0.92, vnoise3(v_localPos * 92.0 + vec3(7.1, 3.3, 8.5)));
                float scuffN = fbm3(v_localPos * 18.0 + vec3(1.1, 4.2, 6.7));
                rough = clamp(rough + (scuffN - 0.5) * 0.24 + (gritFine - 0.5) * 0.14 + gritSpeck * 0.14, 0.44, 0.94);
                albedo = mix(albedo, vec3(0.36, 0.30, 0.22), gritSpeck * 0.18);
                // Crevice grime darkening in concave joints (bakedAo & microCav).
                float crevGrime = clamp(1.0 - vMax * microCav, 0.0, 1.0);
                albedo = mix(albedo, vec3(0.14, 0.11, 0.08), crevGrime * 0.32);
)GLSL" R"GLSL(                if (u_hasChitinTex != 0) {
                    // Phase 5: Bind-space triplanar real Macro Entomology Chitin Photo (zero swimming while walking!).
                    vec3 an = abs(normalize(v_eyeNormal)) + vec3(1e-4);
                    vec3 an2 = an * an;
                    vec3 bn = an2 * an2;
                    bn /= (bn.x + bn.y + bn.z);
                    vec3 cp = v_localPos * 3.6;
                    vec3 dcpX = dFdx(cp), dcpY = dFdy(cp);
                    float chAlb = 0.0, chRgh = 0.0, bnSum = 0.0;
                    vec3 triN = vec3(0.0);
                    if (bn.x > 0.035) {
                        chAlb += textureGrad(u_photoAlbedoArr, vec3(cp.yz, 3.0), dcpX.yz, dcpY.yz).r * bn.x;
                        chRgh += textureGrad(u_photoRhArr, vec3(cp.yz, 3.0), dcpX.yz, dcpY.yz).r * bn.x;
                        vec3 nX = textureGrad(u_photoNormalArr, vec3(cp.yz, 3.0), dcpX.yz, dcpY.yz).xyz * 2.0 - 1.0;
                        triN += vec3(0.0, nX.y, nX.x) * bn.x;
                        bnSum += bn.x;
                    }
                    if (bn.y > 0.035) {
                        chAlb += textureGrad(u_photoAlbedoArr, vec3(cp.xz, 3.0), dcpX.xz, dcpY.xz).r * bn.y;
                        chRgh += textureGrad(u_photoRhArr, vec3(cp.xz, 3.0), dcpX.xz, dcpY.xz).r * bn.y;
                        vec3 nY = textureGrad(u_photoNormalArr, vec3(cp.xz, 3.0), dcpX.xz, dcpY.xz).xyz * 2.0 - 1.0;
                        triN += vec3(nY.x, 0.0, nY.y) * bn.y;
                        bnSum += bn.y;
                    }
                    if (bn.z > 0.035) {
                        chAlb += textureGrad(u_photoAlbedoArr, vec3(cp.xy, 3.0), dcpX.xy, dcpY.xy).r * bn.z;
                        chRgh += textureGrad(u_photoRhArr, vec3(cp.xy, 3.0), dcpX.xy, dcpY.xy).r * bn.z;
                        vec3 nZ = textureGrad(u_photoNormalArr, vec3(cp.xy, 3.0), dcpX.xy, dcpY.xy).xyz * 2.0 - 1.0;
                        triN += vec3(nZ.x, nZ.y, 0.0) * bn.z;
                        bnSum += bn.z;
                    }
                    float invBn = 1.0 / max(bnSum, 1e-4);
                    chAlb *= invBn; chRgh *= invBn; triN *= invBn;
                    N = normalize(N + (triN - N * dot(triN, N)) * 0.28);
                    albedo *= mix(0.82, 1.14, clamp(chAlb * 2.0, 0.0, 1.0));
)GLSL" R"GLSL(                    rough = clamp(rough + (chRgh - 0.50) * 0.26, 0.44, 0.90);
                }
                // Dusty lower limbs, feet/tarsi & undersides: clumpy soil dust coating near ground (yAbove 0.00..0.24).
                float antYAbove = max(v_worldPos.y - v_instBaseY, 0.0);
                if (antYAbove < 0.25 || (antYAbove < 0.32 && N.y < 0.10)) {
                    float dustN = fbm3(v_worldPos * 22.0 + vec3(3.7, 1.3, 6.1)) * 0.65 + gritFine * 0.35;
                    float footDust = smoothstep(0.20, 0.0, antYAbove + (dustN - 0.5) * 0.085);
                    float bellyDust = smoothstep(0.10, -0.55, N.y) * smoothstep(0.32, 0.02, antYAbove) * 0.48;
                    float limbDust = clamp(max(footDust * 0.72, bellyDust) * smoothstep(0.18, 0.78, dustN), 0.0, 0.78);
                    vec3 antSoilDust = vec3(0.31, 0.26, 0.19) * mix(0.84, 1.14, dustN);
                    albedo = mix(albedo, antSoilDust, limbDust * 0.62);
                    rough = mix(rough, max(rough, 0.90), limbDust * 0.85);
                    float dampFeet = footDust * (1.0-smoothstep(0.0,0.065,antYAbove)) * dustN;
                    albedo *= 1.0-0.32*dampFeet;
                    rough = mix(rough,0.34,dampFeet);
                }
                N_coat = N;
                coatW = 0.0;
                coatR = 0.55;
            }
        } else if (matKind >= 7) {
            coatW = 1.0;
            met = 0.0;
            N_coat = N_geo;
            if (matKind == 7) {
                albedo = vec3(0.92,0.85,0.74)*mix(vec3(1.0),vec3(0.65,0.40,0.31),pow(edge,1.8));
                rough = 0.055;
                coatR = 0.042;
            } else if (matKind == 8) {
                albedo = amberIris(v_eyeNormal)*1.20;
                rough = 0.045;
                coatR = 0.034;
            } else {
                albedo *= 0.05;
                rough = 0.038;
                coatR = 0.028;
            }
        }
)GLSL" R"GLSL(
        // Seamless world-space terrain-to-soil blending (v_teamSlot == 4u): anthills & half-buried phone berm
        // rise organically out of the stochastic-bombed 2K Poly Haven dirt with ZERO repeating pattern!
        if (v_teamSlot == 4u && u_hasPhotoTex != 0) {
            vec2 wp = v_worldPos.xz;
            vec2 uv = wp * 0.25;
            vec2 dx = dFdx(uv), dy = dFdy(uv);
            vec2 s = mat2(1.0, 0.0, -0.57735027, 1.15470054) * uv;
            vec2 hi = floor(s), hf = fract(s);
            vec2 v1 = hi, v2 = hi + vec2(1.0, 1.0);
            vec2 v3 = (hf.x > hf.y) ? (hi + vec2(1.0, 0.0)) : (hi + vec2(0.0, 1.0));
            vec3 bRaw = max(vec3(1.0 - max(hf.x, hf.y), min(hf.x, hf.y), abs(hf.x - hf.y)), vec3(1e-4));
            vec3 bw = bRaw * bRaw * sqrt(bRaw);
            bw /= (bw.x + bw.y + bw.z);
            vec2 verts[3] = vec2[3](v1, v2, v3);
            float ws[3] = float[3](bw.x, bw.y, bw.z);
            vec3 albS = vec3(0.0), nrmS = vec3(0.0);
            float rS = 0.0, heightS = 0.0, wSum = 0.0;
            for (int k = 0; k < 3; ++k) {
                if (ws[k] < 0.008) continue;
                vec3 p3 = fract(vec3(verts[k].xyx) * vec3(0.1031, 0.1030, 0.0973));
                p3 += dot(p3, p3.yzx + 33.33);
                vec2 hh = fract((p3.xx + p3.yz) * p3.zy);
                float ang = hh.x * 6.2831853;
                float cs = cos(ang), sn = sin(ang);
                mat2 rot = mat2(cs, -sn, sn, cs);
                vec2 ruv = rot * uv + hh;
                vec2 rdx = rot * dx, rdy = rot * dy;
                albS += textureGrad(u_photoAlbedoArr, vec3(ruv, 0.0), rdx, rdy).rgb * ws[k];
                vec3 nn = textureGrad(u_photoNormalArr, vec3(ruv, 0.0), rdx, rdy).xyz * 2.0 - 1.0;
                nrmS += vec3(cs * nn.x + sn * nn.y, -sn * nn.x + cs * nn.y, nn.z) * ws[k];
                vec2 rh = textureGrad(u_photoRhArr, vec3(ruv, 0.0), rdx, rdy).rg;
                rS += rh.r * ws[k];
                heightS += rh.g * ws[k];
                wSum += ws[k];
            }
            float invW = 1.0 / max(wSum, 1e-4);
            albS *= invW; rS *= invW; heightS *= invW;
            nrmS = normalize(nrmS);
            vec3 soilTone;
            vec3 groundSoil = gardenSoil(wp, albS, heightS, soilTone);
            vec3 worldGroundN = normalize(vec3(nrmS.x * 0.78, max(nrmS.z, 0.30), -nrmS.y * 0.78));
            float groundRough = clamp(rS * 1.18, 0.82, 0.92);
            float hNoise = (vnoise3(v_worldPos * 2.8) - 0.5) * 0.14;
            // 100% seamless match at y=0 skirt, smoothly transitioning to freshly excavated darker earth up the slope.
            float skirtBlend = 1.0 - smoothstep(0.015, 0.48, v_worldPos.y + hNoise);
            vec3 moundExcavated = mix(groundSoil * 0.78, groundSoil * mix(vec3(0.74), clamp(albedo * 1.8, 0.48, 1.15), 0.32), 0.52);
            albedo = mix(moundExcavated, groundSoil, skirtBlend);
            N = normalize(mix(normalize(mix(N, worldGroundN, 0.54)), worldGroundN, skirtBlend * 0.88));
            rough = mix(clamp(groundRough * 0.96, 0.58, 0.96), groundRough, skirtBlend);
            met = 0.0;
            coatW = 0.0;
        }
        // Natural backyard foliage harmonization (matKind == 3): calm neon cartoon saturation to match real 2K soil & Garden HDRI.
)GLSL" R"GLSL(
        if (matKind == 3) {
            float fLuma = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
            albedo = mix(vec3(fLuma), albedo, 0.78) * vec3(0.94, 0.92, 0.86);
            rough = clamp(max(rough, 0.48), 0.48, 0.88);
        }
        // Phase 5: Outdoor Photographic Albedo Calibration (soft saturation roll-off on toy-store neon primaries
        // + organic macro micro-grain variation so food, tins, tubes & ants belong to the exact same outdoor photograph!).
        float propPat = 0.5, propFine = 0.5, propSpeckRaw = 0.0;
        bool hasPropNoise = false;
        if (v_teamSlot != 4u && matKind < 7 && dot(matEmis.rgb, vec3(1.0)) < 0.20) {
            float aMax = max(albedo.r, max(albedo.g, albedo.b));
            float aMin = min(albedo.r, min(albedo.g, albedo.b));
            float sat = (aMax > 1e-4) ? ((aMax - aMin) / aMax) : 0.0;
            float aLuma = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
            float targetSat = (v_teamSlot == 0u) ? 0.78 : 0.86;
            float satRoll = mix(1.0, targetSat, smoothstep(0.58, 0.95, sat));
            albedo = mix(vec3(aLuma), albedo, satRoll);
            // Soft sunlit photographic upper albedo compression (real matte surfaces rarely exceed ~0.82 reflectance).
            albedo = albedo / (vec3(1.0) + max(albedo - vec3(0.76), vec3(0.0)) * 0.45);
            if (v_teamSlot == 0u) {
                propPat = (doProcNoise && matKind == 5) ? stoneGrain : fbm3(v_worldPos * 14.5 + vec3(3.1, 1.7, 5.9));
                propFine = (doProcNoise && matKind == 5) ? stoneFine : vnoise3(v_worldPos * 46.0);
                propSpeckRaw = vnoise3(v_worldPos * 78.0 + vec3(4.2, 8.1, 2.7));
                hasPropNoise = true;
                float grimeSpeck = smoothstep(0.74, 0.94, propSpeckRaw);
                albedo *= mix(0.91, 1.04, propPat) * mix(0.95, 1.03, propFine);
                albedo = mix(albedo, vec3(0.30, 0.24, 0.18), grimeSpeck * 0.22);
                rough = clamp(rough + (propPat - 0.5) * 0.14 + (propFine - 0.5) * 0.08 + grimeSpeck * 0.16, 0.08, 0.97);
            }
        }
        // Phase 5.2: Dropped-in-the-backyard clumpy soil-crumb & dirt patina on ALL grounded food & props (#863)!
        float propYAbove = max(v_worldPos.y - v_instBaseY, 0.0);
        float maxDustH = (matKind == 6) ? 0.155 : 0.195;
        if (v_teamSlot == 0u && matKind < 7 && dot(matEmis.rgb, vec3(1.0)) < 0.15 && propYAbove < maxDustH) {
            float dNoise = hasPropNoise ? (propPat * 0.58 + propFine * 0.42) : (fbm3(v_worldPos * 19.0) * 0.58 + vnoise3(v_worldPos * 56.0) * 0.42);
            float crumbSpeck = smoothstep(0.64, 0.88, hasPropNoise ? propSpeckRaw : vnoise3(v_worldPos * 88.0 + vec3(2.1, 5.3, 1.7)));
            float maxH = (matKind == 6) ? 0.115 : 0.155;
            float hDust = smoothstep(maxH, 0.0, propYAbove + (dNoise - 0.5) * 0.075);
            float dustMask = clamp(hDust * smoothstep(0.16, 0.78, dNoise) + hDust * crumbSpeck * 0.45, 0.0, 1.0);
            float seamAo = mix(0.58, 1.0, smoothstep(0.0, 0.075, propYAbove));
            vec3 soilDust = vec3(0.39, 0.32, 0.23) * mix(0.80, 1.12, dNoise);
            float mixStr = (matKind == 6) ? 0.44 : 0.54;
            albedo = mix(albedo, soilDust, dustMask * mixStr) * seamAo;
            rough = mix(rough, max(rough, 0.92), dustMask * 0.86);
            float contact = (1.0-smoothstep(0.0,0.055,propYAbove))*dNoise;
            albedo *= 1.0-0.28*contact;
            rough = mix(rough,0.32,contact);
            coatW *= (1.0 - dustMask * 0.85);
            met *= (1.0 - dustMask * 0.55);
        }
        // Kaplanyan-Hill / Toksvig screen-space Specular AA: eliminates moving specular shimmer on high-poly meshes.
)GLSL" R"GLSL(
        vec3 dNdx = dFdx(N);
        vec3 dNdy = dFdy(N);
        float nVar = clamp(dot(dNdx, dNdx) + dot(dNdy, dNdy), 0.0, 1.0);
        rough = sqrt(clamp(rough * rough + nVar * 0.48, 0.04, 0.98));
        vec3 dCdx = dFdx(N_coat);
        vec3 dCdy = dFdy(N_coat);
        float cVar = clamp(dot(dCdx, dCdx) + dot(dCdy, dCdy), 0.0, 1.0);
        coatR = sqrt(clamp(coatR * coatR + cVar * 0.44, 0.028, 0.98));
    }
#endif
)GLSL" R"GLSL(
    float keyCoat = matKind == 2 ? 0.36 * (1.0 - smoothstep(0.55, 0.88, rough)) : coatW;
    vec3 coatTint = matKind == 2
        ? mix(vec3(1.0), clamp(albedo * 1.7 + vec3(0.32), 0.0, 1.0), 0.24)
        : (metalPol > 0.001 ? mix(vec3(1.0), clamp(albedo * 1.45 + vec3(0.28), 0.0, 1.0), 0.55 * metalPol) : vec3(1.0));

    // Evaluate the second dielectric interface strictly on wet glassy eyes (matKind >= 7); keep ant chitin natural matte-satin!
    float layerWeight = 0.0;
    if (u_hyperrealism != 0 && matKind >= 7) {
        layerWeight = coatW;
        keyCoat = 0.0;
        coatW = 0.0;
    } else if (u_hyperrealism != 0 && matKind == 2) {
        keyCoat = 0.0;
        coatW = 0.0;
    }
)GLSL" R"GLSL(
    float keyDot = max(dot(N, u_keyDir), 0.0);
    float spotFocus = mix(u_spotParams.x, u_spotParams.y, pow(keyDot, u_spotParams.z));
    float shadowVis = (u_useShadowMap != 0 && keyDot > 0.0) ? samplePbrShadow(v_worldPos, N, u_keyDir) : 1.0;
    float keyShadowMul = mix(1.0 - clamp(u_shadowStrength, 0.0, 0.92), 1.0, shadowVis);
    PBR_MP vec3 baseF0 = isWinterShearling ? vec3(0.010)
                       : (isWinterFurJacket ? vec3(0.014)
                       : (isRainPoncho ? vec3(0.024) : vec3(0.045)));
    PBR_MP vec3 F0 = mix(baseF0, albedo, met);
    vec3 specAcc = vec3(0.0);
    PBR_MP vec3 Lo = evalLight(u_keyDir, u_keyColor * spotFocus * keyShadowMul, N, V, albedo, met, rough, F0, keyCoat, coatR, coatTint, specAcc);
#if defined(ANTS_WEBGL)
)GLSL"
        + R"GLSL(    if (u_quality >= 3) {
        Lo += evalLight(u_fillDir, u_fillColor, N, V, albedo, met, rough, F0, coatW * 0.22, coatR, coatTint, specAcc)
            + evalLight(u_rimDir, u_rimColor, N, V, albedo, met, rough, F0, coatW * 0.28, coatR, coatTint, specAcc);
    } else if (u_quality == 2) {
        Lo += evalDiffuseFill(u_fillDir, u_fillColor, N, albedo, met)
            + evalDiffuseFill(u_rimDir, u_rimColor, N, albedo, met);
        PBR_MP float rimNoL = max(dot(N, u_rimDir), 0.0);
        if (rimNoL > 0.0) {
            PBR_MP float rimNoV = max(dot(N, V), 0.0);
            PBR_MP vec3 rimSpec = F_Schlick(rimNoV, F0) * u_rimColor * (rimNoL * (1.0 - rough) * 0.40);
            specAcc += rimSpec;
            Lo += rimSpec;
        }
    } else {
        Lo += evalDiffuseFill(u_fillDir, u_fillColor, N, albedo, met)
            + evalDiffuseFill(u_rimDir, u_rimColor, N, albedo, met);
    }
#else
    if (u_quality >= 2) {
        Lo += evalLight(u_fillDir, u_fillColor, N, V, albedo, met, rough, F0, coatW * 0.22, coatR, coatTint, specAcc)
            + evalLight(u_rimDir, u_rimColor, N, V, albedo, met, rough, F0, coatW * 0.28, coatR, coatTint, specAcc);
    } else {
        Lo += evalDiffuseFill(u_fillDir, u_fillColor, N, albedo, met)
            + evalDiffuseFill(u_rimDir, u_rimColor, N, albedo, met);
    }
#endif

    if (doProcNoise && matKind == 5) {
        vec3 Hk = normalize(V + u_keyDir);
        float glintMask = smoothstep(0.82, 0.96, vnoise3(v_worldPos * 105.0));
        Lo += u_keyColor * pow(max(dot(N, Hk), 0.0), 112.0) * glintMask * 0.28;
    }
)GLSL" R"GLSL(
#ifndef ANTS_WEBGL
    if (layerWeight > 0.0) {
        coatW = layerWeight;
        vec3 layer = coatW*(coatLight(u_keyDir,u_keyColor*spotFocus*keyShadowMul,N_coat,V,coatR)
                         + coatLight(u_fillDir,u_fillColor,N_coat,V,coatR)
                         + coatLight(u_rimDir,u_rimColor,N_coat,V,coatR));
        Lo = Lo*(1.0-coatW*(0.04+0.96*pow5(1.0-dot(V,N_coat)))) + layer;
        specAcc += layer;
    }
)GLSL" R"GLSL(
    if (u_hyperrealism != 0 && u_glowCount > 0) {
        for (int gi = 0; gi < 8; ++gi) {
            if (gi >= u_glowCount) break;
            vec4 glw = u_glows[gi];
            vec3 toL = vec3(glw.x, 0.42, glw.y) - v_worldPos;
            float dist = length(toL);
            vec3 L = toL / max(dist, 0.001);
            float flick = 0.80 + 0.14*sin(u_time*13.7 + float(gi)*2.3) + 0.08*sin(u_time*27.3 + float(gi)*5.1);
            float rad = max(glw.z * 0.72, 0.42);
            float att = exp(-(dist*dist)/(rad*rad*0.36)) * glw.w * flick;
            vec3 fireCol = u_glowColors[gi] * vec3(1.22, 0.78, 0.34) * (1.25 * att);
            float wrap = clamp((dot(N, L) + 0.35) / 1.35, 0.0, 1.0);
            Lo += albedo * (1.0 - met) * (wrap / PI) * fireCol;
            vec3 fSpec = coatLight(L, fireCol, N_coat, V, matKind == 2 ? 0.48 : max(coatR, 0.15)) * (matKind == 2 ? 0.08 : max(coatW, 0.32));
            Lo += fSpec;
            specAcc += fSpec;
        }
    }
#endif
    PBR_MP vec3 bakedAo = vec3(vMax);
    PBR_MP vec3 aoSoft = mix(vec3(1.0), bakedAo, 0.78);
    if (u_hyperrealism != 0) aoSoft = pow(aoSoft,vec3(1.45));
    PBR_MP vec3 aoEff = mix(vec3(0.92), aoSoft, isGrayAo);
    PBR_MP float aoScalar = dot(aoEff, vec3(0.2126, 0.7152, 0.0722)) * min(microCav, 1.0);
    PBR_MP float geoAo = mix(0.68, 1.0, smoothstep(0.0, 0.28, v_worldPos.y)) * mix(0.74, 1.0, smoothstep(-0.48, 0.52, N.y));
    if (u_hyperrealism != 0) geoAo *= mix(0.52,1.0,smoothstep(0.0,0.18,v_worldPos.y));
    PBR_MP vec3 directAo = mix(vec3(1.0), aoSoft, isGrayAo * (alpha < 0.99 ? 0.16 : 0.56));

    vec3 R = reflect(-V, N);
    float NoV = max(dot(N, V), 0.0);
    PBR_MP float omV5 = pow5(1.0 - NoV);
    PBR_MP float specOccl = (u_quality >= 2)
        ? clamp(pow(NoV + aoScalar, exp2(-16.0 * rough - 1.0)) - 1.0 + aoScalar, 0.0, 1.0)
        : clamp(aoScalar + NoV * (1.0 - rough) * 0.35, 0.0, 1.0);
    PBR_MP float sunLitTerm = shadowVis * smoothstep(-0.12, 0.36, dot(N, u_keyDir));
    PBR_MP vec3 coolShadowTint = mix(vec3(0.84, 0.91, 1.12), vec3(1.0), sunLitTerm);
    PBR_MP vec3 ambDiff = mix(u_groundColor * 0.88, u_skyColor * 1.08, N.y * 0.5 + 0.5) * coolShadowTint * albedo * (1.0 - met) * 0.25 * u_lightMix.x * aoEff * geoAo;
)GLSL" R"GLSL(
#ifndef ANTS_WEBGL
    if (u_hyperrealism != 0) {
        // Phase 5.2: Balanced ~5800K Outdoor Sky Hemisphere + Stronger Warm-Taupe Soil Bounce GI onto undersides (#863).
        float skyW = smoothstep(-0.22, 0.78, N.y);
        float bounceW = smoothstep(0.36, -0.60, N.y);
        float sunExposure = mix(0.60, 1.14, shadowVis);
        vec3 skyHemi = mix(vec3(0.62, 0.76, 0.96), u_skyColor * 0.98, 0.45);
        vec3 bounceDirt = vec3(0.42, 0.35, 0.27) * sunExposure;
        vec3 sideWarm = vec3(0.48, 0.45, 0.40) * (0.80 + 0.20 * sunLitTerm);
        float dirtBoost = (matKind == 2) ? 0.96 : 0.74;
        vec3 giIrrad = mix(sideWarm, skyHemi, skyW) + bounceDirt * (bounceW * dirtBoost + (1.0 - skyW) * 0.22);
        ambDiff = giIrrad * albedo * (1.0 - met) * 0.26 * u_lightMix.x * aoEff * geoAo;
    }
#endif
    PBR_MP float envAtten = (1.0 - rough) * (1.0 - rough);
    PBR_MP vec3 F_env = F0 + (max(vec3(1.0 - rough), F0) - F0) * omV5;
    PBR_MP float metalEnvBoost = mix(1.0, 1.38, metalPol);
    PBR_MP float outfitEnvMul = isWinterShearling ? 0.08 : (isWinterFurJacket ? 0.12 : (isRainPoncho ? 0.35 : 1.0));
#if defined(ANTS_WEBGL)
    PBR_MP vec3 baseEnv = studioEnv(R, rough);
#elif defined(PBR_HYPER_ONLY)
    vec3 baseEnv = (met < 0.05 && rough > 0.72)
        ? mix(vec3(0.15, 0.14, 0.12), vec3(0.45, 0.56, 0.72), clamp(R.y * 0.5 + 0.5, 0.0, 1.0))
        : hyperGardenEnv(R, rough);
#else
    vec3 baseEnv = u_hyperrealism != 0
        ? ((met < 0.05 && rough > 0.72)
               ? mix(vec3(0.15, 0.14, 0.12), vec3(0.45, 0.56, 0.72), clamp(R.y * 0.5 + 0.5, 0.0, 1.0))
               : hyperGardenEnv(R, rough))
        : studioEnv(R, rough);
#endif
    PBR_MP vec3 envSpec = baseEnv * F_env * mix(0.10, 0.84, envAtten) * mix(envAtten, 1.0, met) * metalEnvBoost * outfitEnvMul * specOccl * geoAo * u_lightMix.y;
#ifndef ANTS_WEBGL
    if (u_hyperrealism != 0 && matKind == 2) {
        envSpec *= 0.26;
    }
#endif
    PBR_MP vec3 envCoat = vec3(0.0);
#ifndef PBR_HYPER_ONLY
    if (coatW > 0.005 && u_hyperrealism == 0) {
#if defined(ANTS_WEBGL)
        PBR_MP vec3 coatEnv = baseEnv * mix(1.0, 1.18, clamp(rough - coatR, 0.0, 1.0));
#else
        vec3 coatEnv = studioEnv(R, coatR);
#endif
        envCoat = coatEnv * coatTint * ((0.04 + 0.96 * omV5) * coatW) *
                  (matKind == 2 ? 0.20 : (matKind == 6 ? 0.34 : 0.24)) * specOccl * u_lightMix.y;
    }
#endif

)GLSL"
        + R"GLSL(    PBR_MP vec3 sssBounce = vec3(0.0);
    float rawKeyN = dot(N, u_keyDir);
    if (matKind == 2) {
        float wrapKey = clamp((rawKeyN + 0.30) / 1.30, 0.0, 1.0);
        sssBounce = (albedo * vec3(1.18, 1.08, 0.94) + vec3(0.006, 0.007, 0.008)) * (wrapKey * (1.0 - keyDot)) * 0.22 * aoEff * geoAo * min(u_lightMix.x, 1.15);
    } else if (matKind == 3) {
        float wrapLeaf = clamp((rawKeyN + 0.38) / 1.38, 0.0, 1.0);
        vec3 backH = normalize(u_keyDir + N * 0.42);
        float backTrans = pow(clamp(dot(V, -backH), 0.0, 1.0), 2.8) * 0.45 + pow(clamp(dot(V, -u_rimDir), 0.0, 1.0), 3.0) * 0.28;
)GLSL" R"GLSL(
        vec3 leafTint = albedo * vec3(1.22, 1.18, 0.72) + vec3(0.012, 0.018, 0.004);
        sssBounce = leafTint * (wrapLeaf * (1.0 - keyDot * 0.85) * 0.22 + backTrans * 0.34) * u_keyColor * 0.28 * aoEff * geoAo * min(u_lightMix.x, 1.2);
    } else if (matKind == 4) {
)GLSL" R"GLSL(
        float wrapSoft = clamp((rawKeyN + 0.36) / 1.36, 0.0, 1.0);
        float velvet = pow(1.0 - NoV, 3.4) * rough * 0.15;
        vec3 warmSss = albedo * vec3(1.28, 1.06, 0.80) + vec3(0.014, 0.007, 0.003);
        vec3 velvetTerm = isWinterFurJacket
            ? (albedo * (isWinterShearling ? 0.34 : 0.28) * 0.48 * velvet)
            : ((albedo * 0.72 + vec3(0.16)) * velvet);
        sssBounce = (warmSss * (wrapSoft * (1.0 - keyDot * 0.86)) * 0.24 * u_keyColor * 0.28 + velvetTerm) * aoEff * geoAo * min(u_lightMix.x, 1.2);
    } else if (matKind == 6) {
        float wrapWet = clamp((rawKeyN + 0.44) / 1.44, 0.0, 1.0);
        float rimTrans = pow(1.0 - NoV, 2.2) * 0.38;
        vec3 deepGlow = albedo * vec3(1.36, 1.08, 0.62) + albedo * albedo * 0.35;
        sssBounce = deepGlow * (wrapWet * 0.28 + rimTrans * 0.32) * u_keyColor * 0.26 * aoEff * geoAo * min(u_lightMix.x, 1.2);
    }

    float fresnelRim = pow(1.0 - NoV, 2.6) * smoothstep(-0.22, 0.65, N.y);
    float rimMask = mix(0.18, 1.0, smoothstep(-0.20, 0.85, dot(N, u_rimDir)));
    float rimAlbMix = isWinterFurJacket ? 0.80
                    : (isRainPoncho ? 0.65
                    : ((v_teamSlot != 0u) ? 0.32 : ((matKind == 2 || matKind == 3 || matKind == 6) ? 0.48 : mix(0.22, 0.62, metalPol))));
    vec3 rimTint = mix(u_envRimTint, albedo * 1.35 + u_envRimTint * 0.34, rimAlbMix);
    float rimStr = isWinterShearling ? 0.03
                 : (isWinterFurJacket ? 0.04
                 : (isRainPoncho ? 0.08
                 : (matKind == 6 ? 0.34 : (matKind == 1 ? 0.28 : (matKind == 2 ? (u_hyperrealism != 0 ? 0.08 : 0.34) : (matKind == 3 ? 0.24 : (matKind == 5 ? 0.14 : mix(0.18, 0.32, metalPol))))))));
    PBR_MP vec3 rimGlow = rimTint * fresnelRim * rimMask * rimStr * (1.0 - 0.50 * rough) * u_rimBoost * aoEff * geoAo;
#ifndef ANTS_WEBGL
    if (u_hyperrealism != 0) {
        // Kill fake studio cutout rim-light halo on food, props, foliage & ants; rely on real HDRI Fresnel + physical SSS!
        rimGlow *= 0.22;
        if (matKind == 4 && !isWinterFurJacket) {
            // Warm golden-amber wrap + edge subsurface scattering on organic food (pizza, cheese, crust, potted meat, cracker).
            float foodWrap = clamp((rawKeyN + 0.50) / 1.50, 0.0, 1.0);
            float foodBack = pow(clamp(dot(V, -normalize(u_keyDir + N * 0.48)), 0.0, 1.0), 2.4);
            vec3 foodSss = albedo * vec3(1.32, 0.96, 0.58) + vec3(0.025, 0.010, 0.002);
            sssBounce += foodSss * u_keyColor * (foodWrap * (1.0 - keyDot * 0.78) * 0.16 + foodBack * 0.22) * aoEff * geoAo;
        } else if (matKind == 3) {
            // Living sunlit translucent petal & clover leaf subsurface glow.
            float petalBack = pow(clamp(dot(V, -normalize(u_keyDir + N * 0.55)), 0.0, 1.0), 2.2);
            vec3 botGlow = albedo * vec3(1.28, 1.24, 0.68) + vec3(0.015, 0.022, 0.004);
            sssBounce += botGlow * u_keyColor * (petalBack * 0.32 + clamp((rawKeyN + 0.45) / 1.45, 0.0, 1.0) * (1.0 - keyDot) * 0.14) * aoEff * geoAo;
        }
    }
#endif

)GLSL" R"GLSL(
#ifndef ANTS_WEBGL
    if (u_hyperrealism != 0 && coatW > 0.005) {
        float fc = 0.04+0.96*pow5(1.0-dot(V,N_coat));
        envCoat = hyperGardenEnv(reflect(-V,N_coat),coatR)*fc*coatW*specOccl*u_lightMix.y;
        envSpec *= 1.0-fc*coatW;
        if (matKind == 2) {
            float back = pow(clamp(dot(V,-normalize(u_keyDir+N*0.42)),0.0,1.0),2.8);
            vec3 glow = albedo*vec3(1.58,1.15,1.22)+vec3(0.18,0.054,0.008);
            sssBounce += glow*u_keyColor*back*(0.10+0.48*omV5)*aoEff*geoAo;
        }
    }
#endif
)GLSL" R"GLSL(
    // Phase 5.5 RTS-zoom readability: mip-safe meso-scale chitin contrast + cavity AO, and a distance-aware
    // sky-Fresnel rim / grazing-specular lift. rtsFar is ~0 in close-ups, so macro realism is unchanged.
    PBR_MP vec3 mesoMul = vec3(1.0);
    PBR_MP vec3 rtsRim = vec3(0.0);
    float wppPx = length(fwidth(v_worldPos));
#ifndef ANTS_WEBGL
    if (u_hyperrealism != 0 && alpha >= 0.99) {
        float rtsFar = smoothstep(0.008, 0.020, wppPx);
        float cav = clamp(aoScalar * 1.12, 0.0, 1.0);
        float crown = smoothstep(0.05, 0.85, N.y) * (0.45 + 0.55 * sunLitTerm);
        vec3 cavTone = mix(vec3(0.70, 0.71, 0.74), vec3(1.0), cav);
        vec3 crownTone = mix(vec3(0.96, 0.97, 1.0), vec3(1.07, 1.03, 0.95), crown);
        mesoMul = mix(vec3(1.0), cavTone * crownTone, rtsFar * 0.85);
        float rimGr = pow(1.0 - NoV, 3.0) * smoothstep(-0.10, 0.70, N.y);
        vec3 skyRimCol = mix(vec3(0.62, 0.76, 0.96), u_skyColor, 0.45);
        rtsRim = skyRimCol * rimGr * (0.08 + 0.20 * (1.0 - rough)) * rtsFar * aoEff * geoAo * u_lightMix.x;
        envSpec *= 1.0 + rtsFar * 0.30 * (1.0 - rough) * (0.35 + omV5);
    }
#endif
    PBR_MP vec3 hdrLinear = ((Lo * directAo + ambDiff) * mesoMul + envSpec + envCoat + sssBounce + rimGlow + rtsRim + matEmis.rgb) * u_lightMix.z;
)GLSL" R"GLSL(
    // Two translucent faces approximate the optical path through a tapered shaft.
    float beamAlpha = 0.0;
    if (sunbeam) {
        float t = clamp(v_uv.x, 0.0, 1.0);
        float endDist = min(t, 1.0 - t);
        float cap = smoothstep(0.0, 0.065, endDist);
        float focus = exp(-9.0 * endDist);
        float wnLen = length(v_worldNormal);
        vec3 radial = (wnLen > 1e-4) ? (v_worldNormal / wnLen) : vec3(0.0, 1.0, 0.0);
        float facing = clamp(abs(dot(radial, V)), 0.0, 1.0);
        float feather = pow(max(facing, 1e-4), 2.4);
        float core = mix(0.28, 1.0, v_uv.y) * feather;
        // Continuous angular bands without an atan seam. Filter out subpixel glints.
        float phase = dot(radial, vec3(12.0, 7.0, -9.0)) + 0.7 * sin(u_time * 3.1 + t * 4.0);
        float detail = 1.0 - smoothstep(0.7, 3.0, fwidth(phase));
        float ray = pow(max(0.5 + 0.5 * cos(phase), 1e-4), 5.0) * detail;
        float dust = ray * smoothstep(0.93, 1.0, sin(61.0 * t - 4.0 * u_time + phase));
        float heat = clamp(0.76 * focus + 0.56 * core + 0.16 * ray, 0.0, 1.0);
        vec3 gold = mix(vec3(1.0, 0.42, 0.065), vec3(1.0, 0.92, 0.68), heat);
        hdrLinear = min(gold * (1.25 + 2.6 * heat + 0.55 * ray + 2.0 * dust), vec3(8.0));
        beamAlpha = min(alpha, 0.65) * v_color.a * cap * feather
                  * (0.32 + 0.30 * core + 0.50 * focus + 0.20 * ray + 0.45 * dust);
    } else if (luminous) {
        hdrLinear = (matEmis.rgb + matBase.rgb) * v_color.rgb;
    }
)GLSL" R"GLSL(
    PBR_MP vec3 outCol = u_hyperrealism == 1 ? hdrLinear : linearToSrgb(acesFilm(hdrLinear));
    float outAlpha = 1.0;
    if (sunbeam) {
        outAlpha = min(beamAlpha, 0.72);
    } else if (luminous) {
        outAlpha = alpha * v_color.a;
    } else if (alpha < 0.99) {
        float baseA = clamp(alpha * baseSample.a, 0.0, 1.0);
        float specLuma = u_hyperrealism != 0
            ? clamp(dot(specAcc * directAo + envSpec + envCoat + rimGlow, vec3(0.2126,0.7152,0.0722)),0.0,1.0)
            : dot(acesFilm((specAcc * directAo + envSpec + envCoat + rimGlow) * 1.02), vec3(0.2126, 0.7152, 0.0722));
        outAlpha = clamp(baseA + pow(1.0 - NoV, 3.0) * 0.44 + specLuma * 0.58, 0.0, 0.90);
    }
#if !defined(ANTS_WEBGL)
    if (u_hyperrealism != 0) {
        // The water pass supplies common attenuation. Apply only the chromatic residual here.
        if (v_allowUnderwater > 0.5) {
            float depth = max(0.0,u_waterY-v_worldPos.y);
            // Clear pond water: gentle chromatic residual so a submerged swimmer keeps its green body, tank and goggles.
            outCol *= exp(-vec3(0.85,0.30,0.0)*depth);
        }
    } else
#endif
    if (v_allowUnderwater > 0.5 && v_worldPos.y < 0.0) {
        float depth = clamp(-v_worldPos.y, 0.0, 1.2);
        // Light aqua cast only (the old deep-blue mix swallowed submerged swimmers whole).
        outCol = mix(outCol * vec3(0.72, 0.93, 1.10), vec3(0.06, 0.26, 0.60), clamp(0.05 + (1.0 - exp(-depth * 1.6)) * 0.30, 0.0, 0.42));
    }
    if (u_flyoverFog.a > 0.001) {
        float camDist = length(v_worldPos - u_cameraPos);
        float distHaze = smoothstep(u_flyoverFogDist.x, u_flyoverFogDist.y, camDist);
        float edgeD = min(min(v_worldPos.x, u_mapSize.x - v_worldPos.x), min(v_worldPos.z, u_mapSize.y - v_worldPos.z));
        float edgeHaze = smoothstep(u_flyoverFogDist.z, 0.15, edgeD);
)GLSL"
        + R"GLSL(        float haze = clamp(max(distHaze * 0.86, edgeHaze), 0.0, 1.0) * u_flyoverFog.a;
        outCol = mix(outCol, u_flyoverFog.rgb, haze);
    }
    if (u_fogEnabled != 0 && v_fogExempt < 0.95) {
        PBR_MP float fogLuma = dot(outCol, vec3(0.2126, 0.7152, 0.0722));
        PBR_MP vec3 shroudCol = mix(vec3(fogLuma), outCol, 0.44) * vec3(0.38, 0.43, 0.54);
        outCol = mix(shroudCol, outCol, fogSt.y) * fogSt.x;
    }
    fragColor = vec4(outCol, outAlpha);
}
)GLSL";
    return source.c_str();
}

constexpr const char* kShadowInstancedVs = R"GLSL(
layout(location = 0) in vec3 a_pos;
layout(location = 4) in uvec4 a_meta;
layout(location = 5) in vec4 i_posYaw;
layout(location = 6) in vec4 i_animScale;
layout(location = 7) in vec4 i_teamMeta;
layout(location = 8) in uvec4 a_joints;
layout(location = 9) in vec4 a_weights;

uniform mat4 u_lightViewProj;
uniform sampler2D u_poseTex;
uniform int u_poseRows;
uniform vec3 u_headPivot;
uniform int u_weatherGear;
#if defined(ANTS_WEBGL)
uniform int u_prepassMode;
out vec2 v_worldXZ;
out float v_fogExempt;
#endif
out float v_worldY;
out float v_allowUnderwater;

void main() {
    if ((((a_meta.w & 4u) != 0u) && u_weatherGear != 1) ||
        (((a_meta.w & 8u) != 0u) && u_weatherGear != 2)
#if defined(ANTS_WEBGL)
        || (u_prepassMode != 0 && (a_meta.w & 2u) != 0u)
#endif
        ) {
        v_worldY = 0.0;
        v_allowUnderwater = 0.0;
#if defined(ANTS_WEBGL)
        v_worldXZ = vec2(0.0);
        v_fogExempt = 0.0;
#endif
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        return;
    }
    vec3 mp = a_pos;
    if (u_poseRows > 0) {
        int maxR = u_poseRows - 1;
        float pr = clamp(i_animScale.x, 0.0, float(maxR));
        int rA = int(floor(pr));
        int rCap = clamp(int(floor(i_animScale.y + 0.5)), rA, maxR);
        int rB = min(rA + 1, rCap);
        float f = fract(pr);

        vec4 r0, r1, r2;
        if ((a_meta.w & 32u) != 0u) {
            r0 = vec4(0.0); r1 = vec4(0.0); r2 = vec4(0.0);
            int jIdx[4] = int[4](int(a_joints.x), int(a_joints.y), int(a_joints.z), int(a_joints.w));
            float jW[4] = float[4](a_weights.x, a_weights.y, a_weights.z, a_weights.w);
            for (int k = 0; k < 4; ++k) {
                if (jW[k] <= 0.0001) continue;
                int bx = jIdx[k] * 3;
                r0 += jW[k] * mix(texelFetch(u_poseTex, ivec2(bx + 0, rA), 0), texelFetch(u_poseTex, ivec2(bx + 0, rB), 0), f);
                r1 += jW[k] * mix(texelFetch(u_poseTex, ivec2(bx + 1, rA), 0), texelFetch(u_poseTex, ivec2(bx + 1, rB), 0), f);
                r2 += jW[k] * mix(texelFetch(u_poseTex, ivec2(bx + 2, rA), 0), texelFetch(u_poseTex, ivec2(bx + 2, rB), 0), f);
            }
        } else {
            int baseX = int(a_meta.x) * 3;
            r0 = mix(texelFetch(u_poseTex, ivec2(baseX + 0, rA), 0), texelFetch(u_poseTex, ivec2(baseX + 0, rB), 0), f);
            r1 = mix(texelFetch(u_poseTex, ivec2(baseX + 1, rA), 0), texelFetch(u_poseTex, ivec2(baseX + 1, rB), 0), f);
            r2 = mix(texelFetch(u_poseTex, ivec2(baseX + 2, rA), 0), texelFetch(u_poseTex, ivec2(baseX + 2, rB), 0), f);
        }

        vec4 lp4 = vec4(a_pos, 1.0);
        mp = vec3(dot(r0, lp4), dot(r1, lp4), dot(r2, lp4));
    }
    bool bodyTilt = (i_teamMeta.z < -0.5 || i_teamMeta.z > 1.5);
    float hp = bodyTilt ? ((i_teamMeta.z > 1.5) ? (i_teamMeta.z - 2.0) : 0.0) : i_animScale.w;
    if ((a_meta.w & 16u) != 0u && abs(hp) > 0.0005) {
        float ch = cos(hp);
        float sh = sin(hp);
        vec3 dp = mp - u_headPivot;
        mp = u_headPivot + vec3(dp.x, dp.y * ch + dp.z * sh, -dp.y * sh + dp.z * ch);
    }
    if (bodyTilt) {
        float pitchRad = i_animScale.w;
        float rollRad = i_teamMeta.w;
)GLSL" R"GLSL(        float cr = cos(rollRad);
        float sr = sin(rollRad);
        mp = vec3(mp.x * cr - mp.y * sr, mp.x * sr + mp.y * cr, mp.z);
        float cp = cos(pitchRad);
        float sp = sin(pitchRad);
        mp = vec3(mp.x, mp.y * cp + mp.z * sp, -mp.y * sp + mp.z * cp);
    }
    float cs = cos(i_posYaw.w);
    float sn = sin(i_posYaw.w);
    vec3 rotP = vec3(mp.x * cs + mp.z * sn, mp.y, -mp.x * sn + mp.z * cs) * i_animScale.z;
    vec3 wp = i_posYaw.xyz + rotP;
    v_worldY = wp.y;
    v_allowUnderwater = i_teamMeta.y;
#if defined(ANTS_WEBGL)
    v_worldXZ = wp.xz;
    v_fogExempt = i_teamMeta.z;
#endif
    gl_Position = u_lightViewProj * vec4(wp, 1.0);
}
)GLSL";

constexpr const char* kShadowInstancedFs = R"GLSL(
in float v_worldY;
in float v_allowUnderwater;
#if defined(ANTS_WEBGL)
in vec2 v_worldXZ;
in float v_fogExempt;
uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform int u_prepassMode;
#endif

void main() {
#if defined(ANTS_WEBGL)
    if (u_prepassMode != 0) {
        if (v_allowUnderwater < 0.5 && v_worldY < -0.035) discard;
        if (u_fogEnabled != 0 && v_fogExempt <= 0.05) {
            float rawFog = texture(u_fogTex, clamp(v_worldXZ / u_mapSize, vec2(0.001), vec2(0.999))).r;
            if (smoothstep(0.08, 0.38, rawFog) < 0.005) discard;
        }
        return;
    }
#endif
    if (v_allowUnderwater > 0.5 && v_worldY < -0.01) discard;
}
)GLSL";

constexpr const char* kContactShadowVs = R"GLSL(
layout(location = 0) in vec2 a_unitQuad;
layout(location = 5) in vec4 i_posYaw;
layout(location = 6) in vec4 i_animScale;
layout(location = 7) in vec4 i_teamMeta;

uniform mat4 u_viewProj;
uniform sampler2D u_elevTex;
uniform vec2 u_mapSize;
uniform int u_hasSimElev;
out vec2 v_local;
out vec2 v_worldXZ;
out float v_allowUnderwater;
out float v_fogExempt;

void main() {
    float sc = i_animScale.z;
    vec2 rad = vec2(0.36, 0.28) * sc;
    vec2 center = i_posYaw.xz + vec2(0.05, 0.04) * sc;
    vec2 xz = center + a_unitQuad * rad;
    float gy = 0.003;
    if (u_hasSimElev != 0) {
        vec2 sz = max(u_mapSize, vec2(1.0));
        vec2 euv = clamp(xz / sz, vec2(0.5) / sz, vec2(1.0) - vec2(0.5) / sz);
        vec2 ev = texture(u_elevTex, euv).rg;
        gy += (ev.x * 65280.0 + ev.y * 255.0) * (4.5 / 65535.0);
    }
    v_local = a_unitQuad;
    v_worldXZ = xz;
    v_allowUnderwater = i_teamMeta.y;
    v_fogExempt = i_teamMeta.z;
    gl_Position = u_viewProj * vec4(xz.x, gy, xz.y, 1.0);
}
)GLSL";

constexpr const char* kContactShadowFs = R"GLSL(
in vec2 v_local;
in vec2 v_worldXZ;
in float v_allowUnderwater;
in float v_fogExempt;

uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform float u_contactAlpha;
out vec4 fragColor;

void main() {
    if (v_allowUnderwater > 0.5) discard;
    float r2 = dot(v_local, v_local);
    if (r2 >= 1.0) discard;
    float fogVis = 1.0;
    if (u_fogEnabled != 0 && v_fogExempt < 0.5) {
        float rawFog = texture(u_fogTex, clamp(v_worldXZ / u_mapSize, vec2(0.001), vec2(0.999))).r;
        float explored = smoothstep(0.08, 0.38, rawFog);
        float activeVis = smoothstep(0.60, 0.90, rawFog);
        fogVis = explored * mix(0.42, 1.0, activeVis);
        if (fogVis < 0.005) discard;
    }
    float falloff = exp(-r2 * 3.1) * (1.0 - smoothstep(0.62, 1.0, r2));
    fragColor = vec4(0.045, 0.065, 0.115, falloff * u_contactAlpha * fogVis);
}
)GLSL";

constexpr const char* kSceneFxaaVs = R"GLSL(
out vec2 v_uv;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    v_uv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
)GLSL";

constexpr const char* kSceneFxaaFs = R"GLSL(
#if defined(ANTS_WEBGL)
#define FXAA_MP mediump
#else
#define FXAA_MP
#endif
in vec2 v_uv;
uniform sampler2D u_sceneTex;
uniform vec2 u_invTexSize;
out vec4 fragColor;

FXAA_MP float fxaaLuma(FXAA_MP vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
    FXAA_MP vec3 rgbM  = texture(u_sceneTex, v_uv).rgb;
    FXAA_MP vec3 rgbNW = texture(u_sceneTex, v_uv + vec2(-1.0, -1.0) * u_invTexSize).rgb;
    FXAA_MP vec3 rgbNE = texture(u_sceneTex, v_uv + vec2( 1.0, -1.0) * u_invTexSize).rgb;
    FXAA_MP vec3 rgbSW = texture(u_sceneTex, v_uv + vec2(-1.0,  1.0) * u_invTexSize).rgb;
    FXAA_MP vec3 rgbSE = texture(u_sceneTex, v_uv + vec2( 1.0,  1.0) * u_invTexSize).rgb;

    FXAA_MP float lumaM  = fxaaLuma(rgbM);
    FXAA_MP float lumaNW = fxaaLuma(rgbNW);
    FXAA_MP float lumaNE = fxaaLuma(rgbNE);
    FXAA_MP float lumaSW = fxaaLuma(rgbSW);
    FXAA_MP float lumaSE = fxaaLuma(rgbSE);

    FXAA_MP float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    FXAA_MP float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    FXAA_MP float lumaRange = lumaMax - lumaMin;
    if (lumaRange < max(0.0312, lumaMax * 0.125)) {
        fragColor = vec4(rgbM, 1.0);
        return;
    }

    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));
    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.03125, 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * u_invTexSize;

    FXAA_MP vec3 rgbA = 0.5 * (texture(u_sceneTex, v_uv + dir * (1.0 / 3.0 - 0.5)).rgb +
                               texture(u_sceneTex, v_uv + dir * (2.0 / 3.0 - 0.5)).rgb);
#if defined(ANTS_WEBGL)
    // WebGL2 fast 7-tap edge FXAA (5-tap early-out on flat pixels + 2-tap directional edge blend, skipping outer rgbB taps).
    fragColor = vec4(rgbA, 1.0);
#else
    vec3 rgbB = rgbA * 0.5 + 0.25 * (texture(u_sceneTex, v_uv + dir * -0.5).rgb +
                                     texture(u_sceneTex, v_uv + dir *  0.5).rgb);
    float lumaB = fxaaLuma(rgbB);
    fragColor = vec4((lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB, 1.0);
#endif
}
)GLSL";

}  // namespace
