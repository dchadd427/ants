// Shared GLSL 330 Core / 300 ES shaders for instanced rigid-node 3D ants and 221 map items,
// with RGBA32F texelFetch pose lookup (zero float-filtering extensions), 8-vec3 TeamColorBlock UBO,
// 64-entry MaterialBlock UBO, directional PBR lighting + shadow map, and instanced shadow depth pass.
// Included strictly by renderer_3d.cpp (never carries a #version line; gl_shader.cpp prepends the platform header).

#include <string>

namespace {

// Join long sources once at runtime. Adjacent literals count as one for -Woverlength-strings.
#include "shaders_3d_shadow_pcf.inc"

constexpr const char* kBiteVs = R"GLSL(
struct BiteParams { vec4 bounds; vec4 tint; };
layout(std140) uniform BiteBlock { BiteParams u_bites[64]; };
out vec2 v_biteUV;
flat out vec3 v_crumb;
void setBite(vec2 local, float phase, uint flags) {
    v_biteUV = vec2(-1.0);
    v_crumb = vec3(0.0);
    if (phase <= -100.0 && (flags & 64u) == 0u) {
        int slot = clamp(int(-phase - 100.0), 0, 63);
        vec4 b = u_bites[slot].bounds;
        vec2 tile = vec2(float(slot % 8), float(slot / 8));
        vec2 pixel = clamp((local - b.xy) * b.zw * 32.0, vec2(0.5), vec2(31.5));
        v_biteUV = (tile * 32.0 + pixel) / 256.0;
        v_crumb = u_bites[slot].tint.rgb;
    }
}
)GLSL";

constexpr const char* kBiteFs = R"GLSL(
uniform sampler2D u_biteAtlas;
in vec2 v_biteUV;
flat in vec3 v_crumb;
float biteCoverage() {
    if (v_biteUV.x < 0.0) return 1.0;
    float biteVal = textureLod(u_biteAtlas, v_biteUV, 0.0).r;
    if (biteVal < 0.5) discard;
    return biteVal;
}
)GLSL";

const char* pbrInstancedVs() {
    static const std::string source = std::string(kBiteVs) + std::string(R"GLSL(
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
uniform float u_blinkAngle;   // max local +X eyelid closure radians for ant models (0 for non-blinking assets)
uniform int u_lidCount;       // translation/scale eye parts replayed from the Blink clip (<= 16)
uniform vec4 u_lidIds[16];    // x=eye-part node, y=parent node (-1 = none)
uniform vec4 u_lidOpen[48];   // 3 row-major local 3x4 rows per eye part, open pose
uniform vec4 u_lidClosed[48]; // same, fully closed pose
uniform int u_weatherGear;    // 0=off, 1=snow winter jacket, 2=rain storm poncho
uniform vec4 u_jelloWobble; // xyz = shearX, shearZ, bellyBulge; w = enabled (>0)

out vec3 v_worldPos;
out vec3 v_worldNormal;
out vec3 v_color;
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
        v_color = vec3(1.0);
        v_uv = vec2(0.0);
        v_teamSlot = 0u;
        v_matIdx = 0u;
        v_flags = 0u;
        v_teamId = 0.0;
        v_allowUnderwater = 0.0;
        v_fogExempt = 0.0;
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
)GLSL")
        + R"GLSL(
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
)GLSL"
        + R"GLSL(
            // Per-ant eyelid blink: blend the lid's local open/closed pose by the blink weight and compose it with the
            // parent's current animated pose, so the lid stays seated on the face during every body clip.
            if ((a_meta.w & 2u) != 0u && u_lidCount > 0 && i_teamMeta.w > 0.001 &&
                i_teamMeta.z >= -0.5 && i_teamMeta.z <= 1.5) {
                for (int li = 0; li < 16; ++li) {
                    if (li >= u_lidCount) break;
                    if (int(floor(u_lidIds[li].x + 0.5)) != int(a_meta.x)) continue;
                    float ph = clamp(i_teamMeta.w, 0.0, 1.0);
                    // The Worker has a complete closed eye, not a sliding upper lid.
                    // Seat it in one step after the visible eye has contracted.
                    if ((a_meta.w & 16u) != 0u) ph = step(0.75, ph);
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

)GLSL"
        + R"GLSL(
        vec4 lp4 = vec4(lp, 1.0);
        mp = vec3(dot(r0, lp4), dot(r1, lp4), dot(r2, lp4));

)GLSL"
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

    if (u_jelloWobble.w < 0.01 && (i_teamMeta.z < -0.5 || i_teamMeta.z > 1.5)) {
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
    setBite(mp.xz, i_teamMeta.w, a_meta.w);
    v_worldPos = wp;
    v_worldNormal = rotN;
    v_color = a_color.rgb;
    v_uv = a_uv;
    v_teamSlot = a_meta.y;
    v_matIdx = a_meta.z;
    v_flags = a_meta.w;
    v_teamId = i_teamMeta.x;
    v_allowUnderwater = i_teamMeta.y;
    v_fogExempt = i_teamMeta.z;
    gl_Position = u_viewProj * vec4(wp, 1.0);
}
)GLSL";
    return source.c_str();
}

const char* pbrInstancedFs() {
    static const std::string source = std::string(kBiteFs) + std::string(R"GLSL(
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
in vec3 v_color;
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
uniform float u_shadowSkip; // World distance along the light ray, zero except for grass.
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
uniform bool u_mobileAntReceiver;
#endif
out vec4 fragColor;

)GLSL")
        + kShadowPcf
        + R"GLSL(// Deterministic noise-free weighted PCF over hardware 2x2 bilinear depth compare (sampler2DShadow + GL_LINEAR).
highp float samplePbrShadow(highp vec3 wp, highp vec3 N, highp vec3 L) {
    highp float cosLight = clamp(dot(N, L), 0.0, 1.0);
#if defined(ANTS_WEBGL)
    if (u_mobileAntReceiver) {
        // Rounded ant meshes can still cross their own depth between taps.
        // Add up to a quarter caster texel at grazing angles, capped at zoom-out.
        highp float casterTexel = u_useShadowDynMap != 0
            ? shadowTexelWorld(u_dynLightViewProj, u_shadowDynTexel)
            : shadowTexelWorld(u_lightViewProj, u_shadowTexel);
        wp += N * min(0.012, casterTexel * (0.125 + 0.125 * (1.0 - cosLight)));
    }
#endif
    highp float sh = filteredShadowNormal(wp, N, cosLight, u_quality >= 2, u_shadowSkip);
    // Smooth-shaded curves keep lit vertex normals on facets that turn away
    // from the light. N.L already darkens that band, so fade the self-shadow
    // comparison there instead of stepping along triangle edges.
    return mix(1.0, sh, smoothstep(0.02, 0.22, cosLight));
}

// Cycles per pixel for a world-space frequency; fades detail before it aliases.
float pbrBand(float freq, float pxWorld) {
    return 1.0 - smoothstep(0.25, 0.5, freq * pxWorld);
}

vec3 applyNormalMap(vec3 N, vec3 pos, vec2 uv, float normLayer, float normScale, out float slope) {
    vec3 mapN = texture(u_normalArray, vec3(uv, normLayer)).xyz * 2.0 - 1.0;
    vec2 scaledXY = mapN.xy * normScale;
    slope = length(scaledXY);
    mapN = normalize(vec3(scaledXY, max(mapN.z, 1e-4)));
    vec3 dp1 = dFdx(pos), dp2 = dFdy(pos);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    float dpMax2 = max(dot(dp1, dp1), dot(dp2, dp2));
)GLSL"
        + R"GLSL(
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
)GLSL"
        + R"GLSL(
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

float hash31(vec3 p) {
    vec3 q = fract(p * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}
float vnoise3(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n00 = mix(hash31(i), hash31(i + vec3(1.0, 0.0, 0.0)), f.x);
    float n10 = mix(hash31(i + vec3(0.0, 1.0, 0.0)), hash31(i + vec3(1.0, 1.0, 0.0)), f.x);
    float n01 = mix(hash31(i + vec3(0.0, 0.0, 1.0)), hash31(i + vec3(1.0, 0.0, 1.0)), f.x);
    float n11 = mix(hash31(i + vec3(0.0, 1.0, 1.0)), hash31(i + vec3(1.0, 1.0, 1.0)), f.x);
    return mix(mix(n00, n10, f.y), mix(n01, n11, f.y), f.z);
}
float fbm3(vec3 p) { return vnoise3(p) * 0.65 + vnoise3(p * 2.13 + vec3(13.7, 7.1, 4.3)) * 0.35; }
)GLSL"
        + R"GLSL(float sampleItemFog(vec2 xz) {
    return texture(u_fogTex, clamp(xz / u_mapSize, vec2(0.001), vec2(0.999))).r;
}

void main() {
    if (v_allowUnderwater < 0.5 && v_worldPos.y < -0.035) discard;

    float biteVal = biteCoverage();
    vec2 fogSt = vec2(1.0, 1.0);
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
)GLSL"
        + R"GLSL(
    int matKind = int(floor(matPbr.w + 0.5));
    int hasNorm = (matEmis.w > 0.5 && (v_flags & 1u) != 0u) ? 1 : 0;

    vec3 N = normalize(v_worldNormal);
    if (!gl_FrontFacing) N = -N;
    // Material detail affects lighting, never the shadow receiver position.
    vec3 receiverNormal = N;
    if (matKind == 3) receiverNormal = normalize(mix(N, vec3(0.0, 1.0, 0.0), 0.35));
    float normSlope = 0.0;
    if (u_quality >= 1 && hasNorm == 1 && normScale > 0.0) {
        N = applyNormalMap(N, v_worldPos, v_uv, matLayers.y, normScale, normSlope);
    }

    float stoneGrain = 0.5, stoneFine = 0.5;
    // World size of one pixel. Procedural detail above half a cycle per pixel
    // turns into crawling grain, so each layer fades out before it gets there.
    float pxWorld = length(fwidth(v_worldPos));
#if defined(ANTS_WEBGL)
    bool doProcNoise = false;
#else
    bool doProcNoise = (u_quality >= 2);
#endif
    if (doProcNoise && matKind == 5) {
        stoneGrain = mix(0.5, fbm3(v_worldPos * 16.0), pbrBand(34.0, pxWorld));
        stoneFine = mix(0.5, vnoise3(v_worldPos * 48.0), pbrBand(48.0, pxWorld));
        float g0 = vnoise3(v_worldPos * 22.0);
        float gx = vnoise3(v_worldPos * 22.0 + vec3(0.02, 0.0, 0.0)) - g0;
        float gz = vnoise3(v_worldPos * 22.0 + vec3(0.0, 0.0, 0.02)) - g0;
        float pert = mix(0.32, 0.14, 1.0 - smoothstep(0.38, 0.72, roughness)) * pbrBand(22.0, pxWorld);
        N = normalize(N + vec3(-gx, 0.0, -gz) * pert);
    } else if (doProcNoise && matKind == 6) {
        float r0 = vnoise3(v_worldPos * 24.0);
        float ripX = vnoise3(v_worldPos * 24.0 + vec3(0.02, 0.0, 0.0)) - r0;
        float ripZ = vnoise3(v_worldPos * 24.0 + vec3(0.0, 0.0, 0.02)) - r0;
        N = normalize(N + vec3(-ripX, 0.0, -ripZ) * (0.075 * pbrBand(24.0, pxWorld)));
    }
    vec3 V = (u_isOrtho != 0) ? normalize(u_viewDir) : normalize(u_cameraPos - v_worldPos);

    PBR_MP vec4 baseSample = texture(u_baseArray, vec3(v_uv, matLayers.x));
    PBR_MP vec2 mrSample = texture(u_mrArray, vec3(v_uv, matLayers.z)).rg;
    PBR_MP float rough = clamp(roughness * mrSample.r, 0.04, 0.98);
    PBR_MP float met = clamp(metallic * mrSample.g, 0.0, 1.0);
    if (doProcNoise && matKind == 5) {
        rough = clamp(rough + (stoneGrain - 0.5) * 0.14 + (stoneFine - 0.5) * 0.08, 0.46, 0.96);
    } else if (doProcNoise && matKind == 4) {
        rough = clamp(rough + (vnoise3(v_worldPos * 42.0) - 0.5) * (0.10 * pbrBand(42.0, pxWorld)), 0.12, 0.96);
    }

    float microCav = 1.0;
    if (hasNorm == 1) {
        float pitDepth = smoothstep(0.56, 0.96, mrSample.r);
        microCav = clamp(1.0 - (pitDepth * 0.58 + clamp(normSlope, 0.0, 1.0) * 0.56) * mix(0.22, 0.05, met), 0.74, 1.0);
    }
    if (doProcNoise && matKind == 5) {
        microCav *= mix(0.86, 1.08, stoneGrain) * mix(0.93, 1.06, stoneFine);
    } else if (doProcNoise && matKind == 4) {
        microCav *= mix(0.92, 1.05, mix(0.5, vnoise3(v_worldPos * 32.0), pbrBand(32.0, pxWorld)));
    }

    PBR_MP vec3 bakedCol = clamp(v_color, 0.0, 1.0);
    PBR_MP float vMax = max(max(bakedCol.r, bakedCol.g), bakedCol.b);
    PBR_MP float vMin = min(min(bakedCol.r, bakedCol.g), bakedCol.b);
    PBR_MP float isGrayAo = smoothstep(0.014, 0.003, vMax - vMin) * smoothstep(0.40, 0.46, vMax);
    PBR_MP vec3 vChroma = vMax > 1e-4 ? (bakedCol / vMax) : vec3(1.0);
    PBR_MP vec3 vAlbedoMul = mix(bakedCol, vChroma, isGrayAo);
    PBR_MP vec3 albedo = max(baseCol * baseSample.rgb * vAlbedoMul * microCav, 0.0);

)GLSL"
        + R"GLSL(    if (v_biteUV.x >= 0.0 && (!gl_FrontFacing || biteVal <= 0.62)) {
        float rim = 1.0 - smoothstep(0.5, 0.62, biteVal);
        float blend = gl_FrontFacing ? 0.84 * rim : 1.0;
        float grain = vnoise3(v_worldPos * 47.0);
        float pore = smoothstep(0.64, 0.87, grain) * pbrBand(47.0, pxWorld);
        float ao = gl_FrontFacing ? 1.0 : 0.76 + 0.12 * rim;
        albedo = mix(albedo, v_crumb * ao * (0.90 + grain * 0.19 - pore * 0.38), blend);
        rough = mix(rough, 0.92, blend);
        met *= 1.0 - blend;
        vec2 lo = (floor(v_biteUV * 8.0) * 32.0 + 0.5) / 256.0;
        vec2 hi = lo + 31.0 / 256.0;
        vec2 d = vec2(1.0 / 256.0, 0.0);
        vec2 grad = vec2(
            textureLod(u_biteAtlas, max(lo, v_biteUV-d.xy), 0.0).r -
            textureLod(u_biteAtlas, min(hi, v_biteUV+d.xy), 0.0).r,
            textureLod(u_biteAtlas, max(lo, v_biteUV-d.yx), 0.0).r -
            textureLod(u_biteAtlas, min(hi, v_biteUV+d.yx), 0.0).r);
        N = normalize(N + vec3(grad.x, 0.0, grad.y) * rim * 0.72);
    }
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
        rough = clamp(mix(0.62, 0.74, mrSample.r) - 0.04 * rainWetUp, 0.58, 0.76);
        met = 0.0;
        coatW = 0.04 + 0.06 * rainWetUp;
        coatR = 0.46;
    } else if (isWinterFurJacket) {
        // Cozy ultra-matte warm fur jacket & plush shearling collar/trim (zero plastic/wet sheen)
        rough = isWinterShearling
            ? clamp(mix(0.94, 0.98, mrSample.r), 0.94, 0.98)
            : clamp(mix(0.88, 0.95, mrSample.r), 0.88, 0.96);
        met = 0.0;
        coatW = 0.0;
    }
    float keyCoat = matKind == 2 ? 0.36 * (1.0 - smoothstep(0.55, 0.88, rough)) : coatW;
    vec3 coatTint = matKind == 2
        ? mix(vec3(1.0), clamp(albedo * 1.7 + vec3(0.32), 0.0, 1.0), 0.24)
        : (metalPol > 0.001 ? mix(vec3(1.0), clamp(albedo * 1.45 + vec3(0.28), 0.0, 1.0), 0.55 * metalPol) : vec3(1.0));

)GLSL"
        + R"GLSL(
    float keyDot = max(dot(N, u_keyDir), 0.0);
    float spotFocus = mix(u_spotParams.x, u_spotParams.y, pow(keyDot, u_spotParams.z));
    float shadowVis = (u_useShadowMap != 0 && keyDot > 0.0) ? samplePbrShadow(v_worldPos, receiverNormal, u_keyDir) : 1.0;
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
        float glintMask = smoothstep(0.82, 0.96, vnoise3(v_worldPos * 105.0)) * pbrBand(105.0, pxWorld);
        Lo += u_keyColor * pow(max(dot(N, Hk), 0.0), 112.0) * glintMask * 0.28;
    }

    PBR_MP vec3 bakedAo = vec3(vMax);
    PBR_MP vec3 aoSoft = mix(vec3(1.0), bakedAo, 0.78);
    PBR_MP vec3 aoEff = mix(vec3(0.92), aoSoft, isGrayAo);
    PBR_MP float aoScalar = dot(aoEff, vec3(0.2126, 0.7152, 0.0722)) * min(microCav, 1.0);
    PBR_MP float geoAo = mix(0.68, 1.0, smoothstep(0.0, 0.28, v_worldPos.y)) * mix(0.74, 1.0, smoothstep(-0.48, 0.52, N.y));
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
    PBR_MP float envAtten = (1.0 - rough) * (1.0 - rough);
    PBR_MP vec3 F_env = F0 + (max(vec3(1.0 - rough), F0) - F0) * omV5;
    PBR_MP float metalEnvBoost = mix(1.0, 1.38, metalPol);
    PBR_MP float outfitEnvMul = isWinterShearling ? 0.08 : (isWinterFurJacket ? 0.12 : (isRainPoncho ? 0.35 : 1.0));
    PBR_MP vec3 baseEnv = studioEnv(R, rough);
    PBR_MP vec3 envSpec = baseEnv * F_env * mix(0.10, 0.84, envAtten) * mix(envAtten, 1.0, met) * metalEnvBoost * outfitEnvMul * specOccl * geoAo * u_lightMix.y;
    PBR_MP vec3 envCoat = vec3(0.0);
    if (coatW > 0.005) {
#if defined(ANTS_WEBGL)
        PBR_MP vec3 coatEnv = baseEnv * mix(1.0, 1.18, clamp(rough - coatR, 0.0, 1.0));
#else
        vec3 coatEnv = studioEnv(R, coatR);
#endif
        envCoat = coatEnv * coatTint * ((0.04 + 0.96 * omV5) * coatW) *
                  (matKind == 2 ? 0.20 : (matKind == 6 ? 0.34 : 0.24)) * specOccl * u_lightMix.y;
    }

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
        vec3 leafTint = albedo * vec3(1.22, 1.18, 0.72) + vec3(0.012, 0.018, 0.004);
        sssBounce = leafTint * (wrapLeaf * (1.0 - keyDot * 0.85) * 0.22 + backTrans * 0.34) * u_keyColor * 0.28 * aoEff * geoAo * min(u_lightMix.x, 1.2);
    } else if (matKind == 4) {
)GLSL"
        + R"GLSL(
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
                 : (matKind == 6 ? 0.34 : (matKind == 1 ? 0.28 : (matKind == 2 ? 0.34 : (matKind == 3 ? 0.24 : (matKind == 5 ? 0.14 : mix(0.18, 0.32, metalPol))))))));
    PBR_MP vec3 rimGlow = rimTint * fresnelRim * rimMask * rimStr * (1.0 - 0.50 * rough) * u_rimBoost * aoEff * geoAo;

    PBR_MP vec3 outCol = linearToSrgb(acesFilm((Lo * directAo + ambDiff + envSpec + envCoat + sssBounce + rimGlow + matEmis.rgb) * u_lightMix.z));
    float outAlpha = 1.0;
    if (alpha < 0.99) {
        float baseA = clamp(alpha * baseSample.a, 0.0, 1.0);
        float specLuma = dot(acesFilm((specAcc * directAo + envSpec + envCoat + rimGlow) * 1.02), vec3(0.2126, 0.7152, 0.0722));
        // Keep reflections in the lens color without making the mask opaque at grazing angles.
        outAlpha = matKind == 7 ? baseA
            : clamp(baseA + pow(1.0 - NoV, 3.0) * 0.44 + specLuma * 0.58, 0.0, 0.90);
    }
    if (v_allowUnderwater > 0.5 && v_worldPos.y < 0.0) {
        float depth = clamp(-v_worldPos.y, 0.0, 1.2);
        outCol = mix(outCol * vec3(0.55, 0.86, 1.16), vec3(0.06, 0.26, 0.60), clamp(0.24 + (1.0 - exp(-depth * 1.45)) * 0.44, 0.0, 0.76));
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

const std::string shadowVertex = std::string(kBiteVs) + R"GLSL(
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
    if (i_teamMeta.z < -0.5 || i_teamMeta.z > 1.5) {
        float pitchRad = i_animScale.w;
        float rollRad = i_teamMeta.w;
        float cr = cos(rollRad);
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
    setBite(mp.xz, i_teamMeta.w, a_meta.w);
    v_worldY = wp.y;
    v_allowUnderwater = i_teamMeta.y;
#if defined(ANTS_WEBGL)
    v_worldXZ = wp.xz;
    v_fogExempt = i_teamMeta.z;
#endif
    gl_Position = u_lightViewProj * vec4(wp, 1.0);
}
)GLSL";

const char* const kShadowInstancedVs = shadowVertex.c_str();
const std::string shadowFragment = std::string(kBiteFs) + R"GLSL(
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
    biteCoverage();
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

const char* const kShadowInstancedFs = shadowFragment.c_str();

constexpr const char* kContactShadowVs = R"GLSL(
layout(location = 0) in vec2 a_unitQuad;
layout(location = 5) in vec4 i_posYaw;
layout(location = 6) in vec4 i_animScale;
layout(location = 7) in vec4 i_teamMeta;

uniform mat4 u_viewProj;
out vec2 v_local;
out vec2 v_worldXZ;
out float v_allowUnderwater;
out float v_fogExempt;

void main() {
    float sc = i_animScale.z;
    vec2 rad = vec2(0.36, 0.28) * sc;
    vec2 center = i_posYaw.xz + vec2(0.05, 0.04) * sc;
    vec2 xz = center + a_unitQuad * rad;
    v_local = a_unitQuad;
    v_worldXZ = xz;
    v_allowUnderwater = i_teamMeta.y;
    v_fogExempt = i_teamMeta.z;
    gl_Position = u_viewProj * vec4(xz.x, 0.003, xz.y, 1.0);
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
