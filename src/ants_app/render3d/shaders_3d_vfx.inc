// Shared GLSL 330 Core / 300 ES shaders for instanced 3D volumetric Fire Walls, Bomb Fuse Sparks,
// volumetric multi-stage Bomb Explosions / Dud Sputters, GAP-2 combat/hazard/morph billboards,
// and instanced ground-plane rings (scorch craters, shockwaves, xmarks, power-up glow rings, water splashes).
// Included strictly by vfx_3d.cpp (never carries a #version line; gl_shader.cpp prepends the platform header).

namespace {

constexpr const char* kFireInstancedVs = R"GLSL(
layout(location = 0) in vec2 a_corner;
layout(location = 1) in vec4 a_seed;      // x=phase, y=bx, z=bz, w=rnd
layout(location = 2) in vec4 a_meta;      // x=kind (0=smoke, 1=main, 2=core, 3=spark), y=speed, z=baseSz, w=riseMax
layout(location = 3) in vec4 i_baseScale; // xyz=(cx, minY, cz), w=signed scale (negative allows shroud)
layout(location = 4) in vec4 i_extTime;   // xyz=(halfX, hSpan, halfZ), w=time

uniform mat4 u_viewProj;
uniform vec3 u_camRight;
uniform vec3 u_camUp;
uniform int u_hyperrealism;

out vec2 v_uv;
out vec4 v_info;
out vec3 v_worldPos;
out float v_baseY;
flat out vec3 v_emitterFog;

void main() {
    float kind = a_meta.x;
    float speed = a_meta.y;
    float baseSz = a_meta.z;
    float riseMax = a_meta.w;
    float t = i_extTime.w;
    float age = fract(t * speed + a_seed.x);

    vec2 halfXZ = max(i_extTime.xz, vec2(0.08));
    float hSpan = max(i_extTime.y, 0.25);
    float szMul = 1.0;
    float ySzMul = 1.0;
    if (u_hyperrealism != 0) {
        // Exact 1998 wallup04 sprite bounds (29-31 x 31-33 px = 0.906-0.969 x 0.969-1.031 tiles):
        // continuous cohesive 1-tile fire wall that stays crisply inside classic bounds without overspill!
        halfXZ *= 0.78;
        hSpan *= 0.90;
        szMul = 0.74;
        ySzMul = 0.94;
    }
    float rnd = a_seed.w;
    float ang0 = rnd * 6.2831853;
    vec3 lp = vec3(0.0);
    float radX = baseSz;
    float radY = baseSz;
    float yLiftBias = 0.0;

    if (kind < 0.5) {
        float yFrac = 0.48 + pow(age, 0.86) * riseMax;
        float drift = (0.10 + 0.36 * age) * halfXZ.x;
        lp.x = a_seed.y * halfXZ.x * (0.55 + 0.45 * age) + sin(t * 1.2 + ang0 + age * 3.0) * drift;
        lp.z = a_seed.z * halfXZ.y * (0.55 + 0.45 * age) + cos(t * 1.0 + ang0 * 1.3 + age * 2.6) * drift;
        lp.y = yFrac * hSpan;
        float grow = mix(0.65, 2.05, age);
        radX = baseSz * grow;
        radY = baseSz * grow * 1.15;
    } else if (kind < 1.5) {
        float yFrac = pow(age, 1.12) * riseMax;
        float pinch = mix(1.02, 0.72, smoothstep(0.10, 0.92, age));
        float curlAmt = (0.05 + 0.22 * pow(age, 1.20)) * halfXZ.x;
        float swX = sin(age * 5.2 + ang0 + t * 2.1) * curlAmt + sin(age * 9.0 - t * 2.9 + rnd * 19.0) * curlAmt * 0.32;
        float swZ = cos(age * 4.8 + ang0 * 1.4 + t * 1.8) * curlAmt;
        lp.x = a_seed.y * halfXZ.x * pinch + swX;
        lp.z = a_seed.z * halfXZ.y * pinch + swZ;
        lp.y = yFrac * hSpan;
        float szEnv = smoothstep(0.0, 0.14, age) * mix(1.12, 0.48, smoothstep(0.22, 1.0, age));
        radX = baseSz * szEnv * mix(1.06, 0.74, age);
        radY = baseSz * szEnv * mix(1.15, 1.65, age);
        yLiftBias = 0.58;
    } else if (kind < 2.5) {
        float yFrac = pow(age, 1.06) * riseMax;
        float pinch = mix(0.84, 0.50, age);
        float curlAmt = (0.03 + 0.12 * age) * halfXZ.x;
        lp.x = a_seed.y * halfXZ.x * 0.68 * pinch + sin(age * 6.0 + ang0 + t * 2.6) * curlAmt;
        lp.z = a_seed.z * halfXZ.y * 0.68 * pinch + cos(age * 5.4 + ang0 + t * 2.2) * curlAmt;
        lp.y = yFrac * hSpan;
        float szEnv = smoothstep(0.0, 0.12, age) * mix(1.05, 0.36, smoothstep(0.20, 1.0, age));
        radX = baseSz * szEnv * 0.85;
)GLSL" R"GLSL(        radY = baseSz * szEnv * 1.45;
        yLiftBias = 0.62;
    } else {
        float yFrac = 0.12 + pow(age, 0.90) * riseMax;
        float spiralR = (0.28 + 0.88 * pow(age, 0.85)) * halfXZ.x;
        float theta = ang0 + age * (4.2 + 3.4 * fract(rnd * 7.3)) * (rnd > 0.5 ? 1.0 : -1.0);
        lp.x = a_seed.y * halfXZ.x * 0.65 + cos(theta) * spiralR * 0.45 + sin(t * 2.5 + ang0) * 0.05;
        lp.z = a_seed.z * halfXZ.y * 0.65 + sin(theta) * spiralR * 0.45;
        lp.y = yFrac * hSpan;
        float szEnv = smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.50, 1.0, age) * 0.75);
        radX = baseSz * szEnv;
        radY = baseSz * szEnv * 1.85;
    }

)GLSL" R"GLSL(
    float mScale = (u_hyperrealism != 0) ? 1.0 : abs(i_baseScale.w);
    v_emitterFog = vec3(i_baseScale.x, i_baseScale.z, i_baseScale.w < 0.0 ? 1.0 : 0.0);
    if (u_hyperrealism != 0) {
        radX *= szMul;
        radY *= ySzMul;
        yLiftBias *= 0.62;
    }
    vec3 wCenter = i_baseScale.xyz + lp * mScale;
    float spin = (kind < 2.5) ? (rnd - 0.5) * 0.36 + sin(t * 1.6 + ang0) * 0.12 : sin(age * 6.0 + ang0) * 0.40;
    float cs = cos(spin);
    float sn = sin(spin);
    vec2 rotC = vec2(a_corner.x * cs - a_corner.y * sn, a_corner.x * sn + a_corner.y * cs);
    vec3 wPos = wCenter + (u_camRight * (rotC.x * radX) + u_camUp * ((rotC.y + yLiftBias) * radY)) * mScale;
    gl_Position = u_viewProj * vec4(wPos, 1.0);
    v_uv = a_corner;
    v_info = vec4(age, kind, rnd, t);
    v_baseY = i_baseScale.y;
    v_worldPos = wPos;
}
)GLSL";

constexpr const char* kFireInstancedFs = R"GLSL(
in vec2 v_uv;
in vec4 v_info;
in vec3 v_worldPos;
in float v_baseY;
flat in vec3 v_emitterFog;

uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform int u_hyperrealism;
out vec4 fragColor;
vec4 effectColor(vec4 c, float energy) {
    if (u_hyperrealism != 0) c.rgb = pow(max(c.rgb,vec3(1e-5)),vec3(2.2))*energy;
    return c;
}

float hash21(vec2 p) {
    vec2 q = fract(p * vec2(0.1031, 0.1030));
    q += dot(q, q.yx + 33.33);
    return fract((q.x + q.y) * q.x);
}
float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
               mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x), u.y);
}
float fbm(vec2 p) {
    float v = 0.0;
    float amp = 0.52;
    vec2 q = p;
    mat2 rot = mat2(0.80, 0.60, -0.60, 0.80);
    for (int i = 0; i < 4; ++i) {
        v += amp * vnoise(q);
        q = rot * q * 2.04 + vec2(1.7, 9.2);
        amp *= 0.50;
    }
    return v;
}
vec3 blackbodyFire(float t) {
    float s = clamp(t, 0.0, 1.0);
    vec3 c0 = vec3(0.72, 0.05, 0.005);
    vec3 c1 = vec3(0.98, 0.22, 0.01);
    vec3 c2 = vec3(1.00, 0.54, 0.02);
    vec3 c3 = vec3(1.00, 0.88, 0.16);
    vec3 c4 = vec3(1.00, 0.99, 0.88);
    if (s < 0.28) return mix(c0, c1, s / 0.28);
    if (s < 0.58) return mix(c1, c2, (s - 0.28) / 0.30);
    if (s < 0.84) return mix(c2, c3, (s - 0.58) / 0.26);
    return mix(c3, c4, (s - 0.84) / 0.16);
}

void main() {
    float fogVis = 1.0;
    if (u_fogEnabled != 0) {
        float rawFog = texture(u_fogTex, clamp(v_emitterFog.xy / u_mapSize, vec2(0.001), vec2(0.999))).r;
        if (v_emitterFog.z < 0.5) {
            fogVis = smoothstep(0.58, 0.88, rawFog);
        } else {
            float explored = smoothstep(0.08, 0.38, rawFog);
            float activeVis = smoothstep(0.60, 0.90, rawFog);
            fogVis = explored * mix(0.64, 1.0, activeVis);
        }
        if (fogVis < 0.01) discard;
    }

    float age = v_info.x;
    float kind = v_info.y;
    float rnd = v_info.z;
    float t = v_info.w;
    float groundMask = smoothstep(0.012, 0.072, v_worldPos.y - v_baseY + 0.04);
#if !defined(ANTS_WEBGL)
    if (u_hyperrealism != 0) {
        float relY = v_worldPos.y - v_baseY;
        vec2 flow = v_worldPos.xz * 8.0 + vec2(relY * 3.0, relY * 7.5 - t * 4.1);
        float curl = fbm(flow + vec2(vnoise(flow.yx + t), 0.0));
        groundMask = smoothstep(-0.02, 0.16, relY + (curl - 0.44) * 0.23);
    }
#endif
    if (groundMask < 0.005) discard;

    if (kind < 0.5) {
        float r = length(v_uv);
        if (r > 1.0) discard;
        float n = fbm(v_uv * 2.1 + vec2(rnd * 13.1, -age * 2.6 - t * 0.45));
        float mask = smoothstep(0.98, 0.16, r + (n - 0.5) * 0.52);
        float fade = smoothstep(0.0, 0.24, age) * pow(max(1.0 - smoothstep(0.32, 1.0, age), 1e-5), 1.55);
        float a = mask * fade * 0.18 * groundMask * fogVis;
        if (a < 0.004) discard;
        fragColor = effectColor(vec4(mix(vec3(0.24, 0.13, 0.08), vec3(0.10, 0.10, 0.12), smoothstep(-0.5, 0.7, v_uv.y)), a), 1.0);
        return;
    }
    if (kind > 2.5) {
        vec2 sv = v_uv * vec2(1.25, 0.90);
        float r2 = dot(sv, sv);
        if (r2 > 1.0) discard;
        float core = exp(-r2 * 8.5);
        float halo = exp(-r2 * 2.2) * 0.42;
        float flicker = 0.62 + 0.38 * sin(t * 24.0 + rnd * 53.0);
)GLSL" R"GLSL(        float fade = smoothstep(0.0, 0.08, age) * pow(max(1.0 - smoothstep(0.45, 1.0, age), 1e-5), 1.45);
        float a = clamp((core + halo) * fade * flicker * groundMask, 0.0, 0.96) * fogVis;
        if (a < 0.01) discard;
        fragColor = effectColor(vec4(blackbodyFire(clamp((1.0 - age * 0.75) * 0.72 + core * 0.36, 0.0, 1.0)), a), 1.65);
        return;
    }

    vec2 q = v_uv;
#if !defined(ANTS_WEBGL)
    if (u_hyperrealism != 0) {
        float roots = 1.0 - smoothstep(-0.94, -0.20, q.y);
        float tip = smoothstep(-0.32, 0.90, q.y);
        q.x += tip * 0.16 * sin(q.y * 5.0 - t * 8.0 + rnd * 31.0);
        q.x *= 1.0 - roots * 0.17 + tip * 0.68;
        groundMask *= 1.0 - roots * 0.54;
    }
#endif
    float pinchTop = mix(0.84, 1.60, smoothstep(-0.65, 0.92, q.y));
    float r = length(vec2(q.x * pinchTop, q.y * 0.94 + 0.08));
    if (r > 1.10) discard;
    vec2 nCoord = vec2(q.x * 2.5 + rnd * 19.7, q.y * 2.2 - age * 4.8 - t * 1.75);
    float n1 = fbm(nCoord);
)GLSL" R"GLSL(
    float n2 = fbm(nCoord * 1.55 + vec2((n1 - 0.5) * 1.45, -age * 2.4));
    float rawD = (1.0 - smoothstep(0.05, 1.02, r)) + (n2 - 0.47) * mix(0.46, 0.96, age);
    float erodeLo = mix(0.18, 0.62, pow(age, 1.10));
    float density = smoothstep(erodeLo, erodeLo + mix(0.38, 0.24, age), rawD);
    float lifeFade = smoothstep(0.0, 0.10, age) * pow(max(1.0 - smoothstep(0.38, 1.0, age), 1e-5), 1.40);
    if (step(1.5, kind) < 0.5) {
        float a = clamp(density * lifeFade * groundMask * (u_hyperrealism != 0 ? 0.76 : 0.64), 0.0, 0.92) * fogVis;
        if (a < 0.008) discard;
        float temp = clamp((1.0 - clamp(age * 0.92 + max(0.0, q.y) * 0.26, 0.0, 1.0)) * 0.72 + density * 0.34 - r * 0.26, 0.0, 0.88);
        vec3 fc = blackbodyFire(temp);
        if (u_hyperrealism != 0) fc *= vec3(1.0, 0.64, 0.34);
        fragColor = effectColor(vec4(fc, a), 0.54);
    } else {
        float a = clamp(density * lifeFade * groundMask * (u_hyperrealism != 0 ? 0.36 : 0.28), 0.0, 0.58) * fogVis;
        if (a < 0.006) discard;
        vec3 fc = blackbodyFire(clamp((1.0 - age * 0.75) * 0.65 + density * 0.45 - r * 0.20, 0.35, 1.0));
        if (u_hyperrealism != 0) fc *= vec3(1.0, 0.78, 0.48);
        fragColor = effectColor(vec4(fc, a), 0.82);
    }
}
)GLSL";

constexpr const char* kSparkInstancedVs = R"GLSL(
layout(location = 0) in vec2 a_corner;
layout(location = 1) in vec4 a_dir;      // xyz=unit ejection dir, w=phase
layout(location = 2) in vec4 a_meta;     // x=kind (0=smoke, 1=core, 2=streak, 3=crackle), y=speed, z=size, w=rnd
layout(location = 3) in vec4 i_posRad;   // xyz=world fuse tip, w=radius
layout(location = 4) in vec4 i_timeMeta; // x=time, y=seed, z=intensity, w=allowShroud

uniform mat4 u_viewProj;
uniform vec3 u_camRight;
uniform vec3 u_camUp;
uniform int u_hyperrealism;

out vec2 v_uv;
out vec4 v_info;
flat out vec3 v_emitterFog;
out float v_intensity;

void main() {
    float kind = a_meta.x;
    float speed = a_meta.y;
    float baseSz = a_meta.z;
    float rnd = fract(a_meta.w + i_timeMeta.y * 0.37);
    float t = i_timeMeta.x;
    float age = fract(t * speed + a_dir.w + i_timeMeta.y);
    vec3 wOrigin = i_posRad.xyz;
    float R = max(i_posRad.w, 0.032);
    vec3 wPos = wOrigin;

    if (kind < 0.5) {
        float drift = age * R * 4.4;
        vec3 off = vec3(
            a_dir.x * R * 0.7 * age + sin(t * 2.2 + rnd * 19.0 + age * 4.0) * R * 0.9 * age,
            R * 0.35 + drift,
            a_dir.z * R * 0.7 * age + cos(t * 1.9 + rnd * 15.0 + age * 3.5) * R * 0.9 * age
        );
        float rad = baseSz * R * mix(0.55, 2.2, age);
        wPos = wOrigin + off + (u_camRight * a_corner.x + u_camUp * a_corner.y) * rad;
    } else if (kind < 1.5) {
        float pulse = 0.88 + 0.18 * sin(t * 26.0 + rnd * 47.0) + 0.08 * cos(t * 41.0 + rnd * 13.0);
        vec3 jitter = a_dir.xyz * (R * 0.12 * sin(t * 31.0 + rnd * 29.0));
        float rad = baseSz * R * pulse;
        float spin = t * (rnd > 0.5 ? 4.5 : -4.0) + rnd * 6.2831853;
        float cs = cos(spin);
        float sn = sin(spin);
        vec2 rc = vec2(a_corner.x * cs - a_corner.y * sn, a_corner.x * sn + a_corner.y * cs);
        wPos = wOrigin + jitter + (u_camRight * rc.x + u_camUp * rc.y) * rad;
    } else if (kind < 2.5) {
        float burstId = floor(t * speed + a_dir.w + i_timeMeta.y);
        float jAng = fract(sin(burstId * 91.7 + rnd * 311.7) * 43758.5453) * 6.2831853;
        vec3 ejDir = normalize(a_dir.xyz + vec3(cos(jAng) * 0.30, 0.24 + 0.18 * sin(jAng * 2.3), sin(jAng) * 0.30));
        float v0 = R * (2.2 + 2.3 * fract(rnd * 13.7));
        float grav = R * 4.6;
        float tDrag = (1.0 - exp(-age * 2.4)) / 2.4;
        vec3 disp = ejDir * (v0 * tDrag) + vec3(0.0, -0.5 * grav * age * age, 0.0);
        vec3 vel = ejDir * (v0 * exp(-age * 2.4)) + vec3(0.0, -grav * age, 0.0);
        vec2 v2 = vec2(dot(vel, u_camRight), dot(vel, u_camUp));
        float vLen = length(v2);
        vec2 dir2 = vLen > 1e-4 ? (v2 / vLen) : vec2(0.0, 1.0);
        vec2 perp2 = vec2(-dir2.y, dir2.x);
        float life = smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.48, 1.0, age));
        float streakLen = baseSz * R * mix(0.85, 2.25, clamp(vLen / max(R * 3.5, 0.01), 0.0, 1.0)) * life;
        float streakW = baseSz * R * 0.24 * mix(1.0, 0.45, age);
        vec2 local2 = dir2 * (a_corner.y * streakLen) + perp2 * (a_corner.x * streakW);
        wPos = wOrigin + disp + u_camRight * local2.x + u_camUp * local2.y;
    } else {
        float burstId = floor(t * speed + a_dir.w + i_timeMeta.y);
        float jAng = fract(sin(burstId * 67.3 + rnd * 197.1) * 43758.5453) * 6.2831853;
        vec3 ejDir = normalize(a_dir.xyz + vec3(cos(jAng) * 0.35, 0.24, sin(jAng) * 0.35));
)GLSL" R"GLSL(
        float dist = R * (0.85 + 1.45 * fract(rnd * 7.1)) * pow(age, 0.72);
        vec3 disp = ejDir * dist + vec3(0.0, -R * 1.1 * age * age, 0.0);
        float pop = smoothstep(0.0, 0.14, age) * (1.0 - smoothstep(0.26, 0.78, age));
        float rad = baseSz * R * pop * (0.75 + 0.40 * sin(t * 36.0 + rnd * 61.0));
        float spin = rnd * 6.2831853 + age * 2.2;
        float cs = cos(spin);
        float sn = sin(spin);
        vec2 rc = vec2(a_corner.x * cs - a_corner.y * sn, a_corner.x * sn + a_corner.y * cs);
        wPos = wOrigin + disp + (u_camRight * rc.x + u_camUp * rc.y) * rad;
    }

    gl_Position = u_viewProj * vec4(wPos, 1.0);
    v_uv = a_corner;
    v_info = vec4(age, kind, rnd, t);
    v_emitterFog = vec3(i_posRad.xz, i_timeMeta.w);
    v_intensity = i_timeMeta.z;
}
)GLSL";

constexpr const char* kSparkInstancedFs = R"GLSL(
in vec2 v_uv;
in vec4 v_info;
flat in vec3 v_emitterFog;
in float v_intensity;

uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform int u_hyperrealism;
out vec4 fragColor;
vec4 effectColor(vec4 c, float energy) {
    if (u_hyperrealism != 0) c.rgb = pow(max(c.rgb,vec3(1e-5)),vec3(2.2))*energy;
    return c;
}

vec3 sparkColor(float heat) {
    float s = clamp(heat, 0.0, 1.0);
    vec3 c0 = vec3(0.95, 0.18, 0.01);
    vec3 c1 = vec3(1.00, 0.56, 0.04);
    vec3 c2 = vec3(1.00, 0.90, 0.28);
    vec3 c3 = vec3(1.00, 0.99, 0.92);
    if (s < 0.33) return mix(c0, c1, s / 0.33);
    if (s < 0.70) return mix(c1, c2, (s - 0.33) / 0.37);
    return mix(c2, c3, (s - 0.70) / 0.30);
}

void main() {
    float fogVis = 1.0;
    if (u_fogEnabled != 0) {
        float rawFog = texture(u_fogTex, clamp(v_emitterFog.xy / u_mapSize, vec2(0.001), vec2(0.999))).r;
        if (v_emitterFog.z < 0.5) {
            fogVis = smoothstep(0.58, 0.88, rawFog);
        } else {
            float explored = smoothstep(0.08, 0.38, rawFog);
            float activeVis = smoothstep(0.60, 0.90, rawFog);
            fogVis = explored * mix(0.64, 1.0, activeVis);
        }
        if (fogVis < 0.01) discard;
    }

    float age = v_info.x;
    float kind = v_info.y;
    float rnd = v_info.z;
    float t = v_info.w;
    if (kind < 0.5) {
        float r = length(v_uv);
        if (r > 1.0) discard;
        float puff = smoothstep(1.0, 0.14, r);
        float fade = smoothstep(0.0, 0.22, age) * pow(max(1.0 - smoothstep(0.30, 1.0, age), 1e-5), 1.5);
        float a = puff * fade * 0.14 * fogVis;
        if (a < 0.005) discard;
        fragColor = effectColor(vec4(mix(vec3(0.42, 0.36, 0.30), vec3(0.20, 0.22, 0.26), age), a), 1.0);
        return;
    }
    if (kind < 1.5) {
        float r = length(v_uv);
        if (r > 1.0) discard;
        float ang = atan(v_uv.y, v_uv.x);
        float rays = pow(max(abs(cos(ang * 3.0 + rnd * 6.283)), 1e-5), 10.0) * 0.42 + pow(max(abs(cos(ang * 5.0 - t * 7.5)), 1e-5), 14.0) * 0.30;
        float core = exp(-r * r * 11.5);
        float corona = exp(-r * r * 3.6) * (0.58 + rays);
        float intensity = clamp(core * 1.25 + corona, 0.0, 1.0);
        if (intensity < 0.02) discard;
        float heat = clamp(core * 0.96 + corona * 0.52, 0.0, 1.0);
        fragColor = effectColor(vec4(sparkColor(heat), clamp(intensity * 0.88 * v_intensity, 0.0, 0.96) * fogVis), 7.0);
        return;
    }
    if (kind < 2.5) {
        float headDist = length(vec2(v_uv.x * 1.15, (v_uv.y - 0.55) * 1.7));
        float tailProfile = smoothstep(-1.0, 0.65, v_uv.y) * smoothstep(1.0, 0.55, v_uv.y);
        float widthMask = exp(-v_uv.x * v_uv.x * mix(7.0, 3.2, clamp(v_uv.y * 0.5 + 0.5, 0.0, 1.0)));
        float body = widthMask * tailProfile;
        float head = exp(-headDist * headDist * 5.5);
        float flicker = 0.68 + 0.32 * sin(t * 36.0 + rnd * 89.0);
        float life = smoothstep(0.0, 0.06, age) * pow(max(1.0 - smoothstep(0.38, 1.0, age), 1e-5), 1.35);
        float a = clamp((head * 1.05 + body * 0.82) * life * flicker * v_intensity, 0.0, 0.96) * fogVis;
        if (a < 0.015) discard;
        float heat = clamp((1.0 - age * 0.72) * 0.64 + head * 0.46 + max(0.0, v_uv.y) * 0.16, 0.0, 1.0);
        fragColor = effectColor(vec4(sparkColor(heat), a), 7.0);
        return;
    }

    float r = length(v_uv);
    if (r > 1.0) discard;
    float star = max(exp(-abs(v_uv.x) * 8.5) * exp(-abs(v_uv.y) * 2.2),
                     exp(-abs(v_uv.y) * 8.5) * exp(-abs(v_uv.x) * 2.2));
    float dotC = exp(-r * r * 12.0);
    float fade = smoothstep(0.0, 0.10, age) * (1.0 - smoothstep(0.28, 0.84, age));
    float a = clamp((dotC + star * 0.82) * fade * 0.94 * v_intensity, 0.0, 0.96) * fogVis;
    if (a < 0.02) discard;
    fragColor = effectColor(vec4(sparkColor(clamp(0.62 + dotC * 0.42 - age * 0.30, 0.0, 1.0)), a), 7.0);
}
)GLSL";

constexpr const char* kVfxBillboardVs = R"GLSL(
layout(location = 0) in vec2 a_corner;
layout(location = 1) in vec4 i_posSize; // xyz=worldPos, w=size
layout(location = 2) in vec4 i_anim;    // x=age, y=aspect, z=spin, w=seed
layout(location = 3) in vec4 i_color;   // rgba
layout(location = 4) in vec4 i_meta;    // x=kind, y=param0, z=param1, w=fogExempt

uniform mat4 u_viewProj;
uniform vec3 u_camRight;
uniform vec3 u_camUp;
uniform int u_hyperrealism;

out vec2 v_uv;
out vec4 v_anim;
out vec4 v_color;
out vec4 v_meta;
out vec3 v_worldPos;

void main() {
    float cs = cos(i_anim.z);
    float sn = sin(i_anim.z);
    vec2 sc = vec2(a_corner.x * i_posSize.w, a_corner.y * i_posSize.w * i_anim.y);
    vec2 rc = vec2(sc.x * cs - sc.y * sn, sc.x * sn + sc.y * cs);
    vec3 wPos = i_posSize.xyz + u_camRight * rc.x + u_camUp * rc.y;
    gl_Position = u_viewProj * vec4(wPos, 1.0);
    v_uv = a_corner;
    v_anim = i_anim;
    v_color = i_color;
    v_meta = i_meta;
    v_worldPos = wPos;
}
)GLSL";

constexpr const char* kVfxBillboardFs = R"GLSL(
in vec2 v_uv;
in vec4 v_anim;
in vec4 v_color;
in vec4 v_meta;
in vec3 v_worldPos;

uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform int u_hyperrealism;
out vec4 fragColor;
vec4 effectColor(vec4 c, float energy) {
    if (u_hyperrealism != 0) c.rgb = pow(max(c.rgb,vec3(1e-5)),vec3(2.2))*energy;
    return c;
}

float bbHash(vec2 p) {
    vec2 q = fract(p * vec2(0.1031, 0.1030));
    q += dot(q, q.yx + 33.33);
    return fract((q.x + q.y) * q.x);
}
float bbNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(bbHash(i), bbHash(i + vec2(1.0, 0.0)), u.x),
               mix(bbHash(i + vec2(0.0, 1.0)), bbHash(i + vec2(1.0, 1.0)), u.x), u.y);
}
float bbFbm(vec2 p) {
    float v = 0.0;
    float amp = 0.55;
    mat2 rot = mat2(0.80, 0.60, -0.60, 0.80);
    for (int i = 0; i < 3; ++i) {
        v += amp * bbNoise(p);
        p = rot * p * 2.05 + vec2(3.1, 7.7);
        amp *= 0.48;
    }
    return v;
}
vec3 bbFireRamp(float t) {
    float s = clamp(t, 0.0, 1.0);
    vec3 c0 = vec3(0.45, 0.03, 0.005);
    vec3 c1 = vec3(0.96, 0.22, 0.01);
    vec3 c2 = vec3(1.00, 0.58, 0.04);
    vec3 c3 = vec3(1.00, 0.94, 0.35);
    vec3 c4 = vec3(1.00, 0.99, 0.92);
    if (s < 0.25) return mix(c0, c1, s / 0.25);
    if (s < 0.55) return mix(c1, c2, (s - 0.25) / 0.30);
    if (s < 0.82) return mix(c2, c3, (s - 0.55) / 0.27);
    return mix(c3, c4, (s - 0.82) / 0.18);
}

void main() {
    float fogVis = 1.0;
    if (u_fogEnabled != 0 && v_meta.w < 0.5) {
        fogVis = smoothstep(0.58, 0.88, texture(u_fogTex, clamp(v_worldPos.xz / u_mapSize, vec2(0.001), vec2(0.999))).r);
        if (fogVis < 0.01) discard;
    }

    float age = v_anim.x;
    float seed = v_anim.w;
    float kind = v_meta.x;
    float r = length(v_uv);

    if (kind < 0.5) {
        // 0: Volumetric FBM fireball / flame plume
        if (r > 1.05) discard;
        vec2 nc = v_uv * 2.35 + vec2(seed * 17.3, -age * 3.4);
        float n1 = bbFbm(nc);
        float n2 = bbFbm(nc * 1.7 + vec2((n1 - 0.5) * 1.4, -age * 2.0));
        float ridge = 1.0 - abs(n2 * 2.0 - 1.0);
        float d = (1.0 - smoothstep(0.08, 1.02, r)) + (n2 - 0.45) * 0.65;
        float erode = mix(0.14, 0.56, age);
        float mask = smoothstep(erode, erode + 0.34, d);
        float a = clamp(mask * v_color.a, 0.0, 1.0) * fogVis;
        if (a < 0.01) discard;
        float heat = clamp((1.0 - age * 0.78) * 0.72 + ridge * 0.38 - r * 0.32 + v_meta.y * 0.25, 0.0, 1.0);
        vec3 col = bbFireRamp(heat) * mix(vec3(1.0), v_color.rgb, 0.35);
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }
    if (kind < 1.5) {
        // 1: Volumetric 3D-shaded cauliflower smoke / steam / cartoon combat dust puff
        if (r > 1.0) discard;
        float n = bbFbm(v_uv * 2.4 + vec2(seed * 21.7, -age * 1.4));
        float d = r + (n - 0.5) * 0.46;
        float mask = smoothstep(0.98, 0.26, d);
        float a = clamp(mask * v_color.a, 0.0, 0.96) * fogVis;
        if (a < 0.01) discard;
        float domeZ = sqrt(max(0.0, 1.0 - clamp(r * r, 0.0, 1.0)));
        vec3 fakeN = normalize(vec3(v_uv.x * 0.75, v_uv.y * 0.75 + 0.28, domeZ));
        float lit = clamp(dot(fakeN, normalize(vec3(-0.32, 0.82, 0.48))) * 0.5 + 0.62, 0.32, 1.18);
        vec3 warmRim = v_color.rgb * lit + vec3(0.12, 0.06, 0.02) * v_meta.y * (1.0 - r);
)GLSL" R"GLSL(
        fragColor = effectColor(vec4(warmRim, a), 1.0);
        return;
    }
    if (kind < 2.5) {
        // 2: Detonation flash / starburst / comic impact star
        if (r > 1.0) discard;
        float ang = atan(v_uv.y, v_uv.x);
        float raysN = max(4.0, v_meta.y);
        float spikes = pow(max(abs(cos(ang * raysN * 0.5 + seed * 6.283)), 1e-5), mix(3.5, 9.0, v_meta.z));
        float core = exp(-r * r * 7.5);
        float halo = exp(-r * r * 2.6) * (0.35 + 0.65 * spikes);
        float m = clamp(core * 1.15 + halo * (1.0 - smoothstep(0.65, 1.0, r)), 0.0, 1.0);
        float a = m * v_color.a * fogVis;
        if (a < 0.01) discard;
        vec3 col = mix(v_color.rgb, vec3(1.0, 0.99, 0.92), clamp(core * 0.85, 0.0, 1.0));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }
    if (kind < 3.5) {
        // 3: Velocity-aligned tapered spark streak / water droplet / confetti fleck
        float tail = smoothstep(-1.0, 0.55, v_uv.y) * smoothstep(1.0, 0.45, v_uv.y);
        float width = exp(-v_uv.x * v_uv.x * mix(7.0, 2.8, clamp(v_uv.y * 0.5 + 0.5, 0.0, 1.0)));
        float head = exp(-dot(vec2(v_uv.x * 1.15, (v_uv.y - 0.45) * 1.7), vec2(v_uv.x * 1.15, (v_uv.y - 0.45) * 1.7)) * 5.5);
        float a = clamp((head * 0.90 + width * tail * 0.72) * v_color.a, 0.0, 1.0) * fogVis;
        if (a < 0.015) discard;
        vec3 col = mix(v_color.rgb, vec3(1.0, 0.98, 0.90), clamp(head * 0.55, 0.0, 1.0));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }

    if (kind < 4.5) {
        // 4: Class-themed getpow morph cocoon — mode 0 (param1 <= 0.5): upward luminous energy column + twin
        // counter-rotating upward-spiraling helical light ribbons; mode 1 (param1 > 0.5): translucent rim aura veil.
        if (v_meta.z > 0.5) {
            vec2 e = vec2(v_uv.x * 1.12, v_uv.y * 0.96);
            float er2 = dot(e, e);
            if (er2 > 1.0) discard;
            float er = sqrt(er2);
            float edgeKill = 1.0 - smoothstep(0.68, 1.0, er);
            float softShell = exp(-er2 * mix(4.2, 2.8, v_meta.y));
            float dr = er - 0.62;
            float rimWave = 0.58 + 0.42 * sin(v_uv.y * 6.2 - age * 15.0 + seed * 6.28318);
            float rim = exp(-(dr * dr) * 26.0) * rimWave;
            float shimmer = 0.85 + 0.15 * sin(v_uv.y * 9.5 - age * 20.0 + seed * 12.56637);
            float intensity = clamp((softShell * 0.30 + rim * 0.64) * edgeKill * shimmer, 0.0, 1.0);
            float a = intensity * v_color.a * fogVis;
            if (a < 0.01) discard;
            vec3 col = mix(v_color.rgb, vec3(1.0, 0.98, 0.90), clamp(rim * 0.18 + v_meta.y * 0.12, 0.0, 1.0));
            fragColor = effectColor(vec4(col, a), 1.0);
            return;
        }
        float envY = smoothstep(-1.0, -0.30, v_uv.y) * smoothstep(1.0, 0.24, v_uv.y);
        float edgeX = 1.0 - smoothstep(0.76, 1.0, abs(v_uv.x));
        float amp = mix(0.56, 0.38, v_meta.y) * (0.76 + 0.24 * envY);
        float phaseA = v_uv.y * 5.8 - age * 17.5 + seed * 6.28318;
        float phaseB = v_uv.y * 5.8 - age * 17.5 + seed * 6.28318 + 1.55;
        float dxA = (v_uv.x - sin(phaseA) * amp) * 8.2;
        float dxB = (v_uv.x + sin(phaseB) * amp) * 8.2;
        float frontA = 0.56 + 0.44 * cos(phaseA);
        float frontB = 0.56 + 0.44 * cos(phaseB);
        float ribbonA = exp(-(dxA * dxA)) * frontA;
        float ribbonB = exp(-(dxB * dxB)) * frontB;
)GLSL" R"GLSL(
        float stream = 0.84 + 0.16 * sin(v_uv.y * 8.5 - age * 22.0 + seed * 6.28318);
        float pillar = exp(-v_uv.x * v_uv.x * mix(6.8, 3.8, v_meta.y)) * envY * stream;
        float ribbons = (ribbonA + ribbonB) * 0.94 * envY;
        float intensity = clamp((pillar * 0.24 + ribbons) * edgeX, 0.0, 1.0);
        float a = intensity * v_color.a * fogVis;
        if (a < 0.01) discard;
        vec3 col = mix(v_color.rgb, vec3(1.0, 0.98, 0.86),
                       clamp((ribbonA + ribbonB) * 0.24 + pillar * 0.16 + v_meta.y * 0.14, 0.0, 1.0));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }

    if (kind < 5.5) {
        // 5: Crisp slanted 3D falling rain streak (silky silver-blue core + soft trailing tail)
        float along = v_uv.y * 0.5 + 0.5;
        float lenMask = smoothstep(0.0, 0.15, along) * smoothstep(1.0, 0.18, along);
        float coreW = exp(-v_uv.x * v_uv.x * mix(11.0, 5.8, 1.0 - along));
        float a = clamp(coreW * lenMask * v_color.a, 0.0, 0.85) * fogVis;
        if (a < 0.01) discard;
        vec3 col = mix(v_color.rgb, vec3(0.94, 0.98, 1.00), clamp(coreW * (1.0 - along) * 0.48, 0.0, 1.0));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }

    // 6: Crisp soft 3D snowflake (powdery radial core + delicate 6-fold crystalline shimmer)
    if (r > 1.0) discard;
    float ang = atan(v_uv.y, v_uv.x);
    float crystal = 0.5 + 0.5 * cos(ang * 6.0 + seed * 6.28318);
    float starMask = mix(1.0, 0.72 + 0.28 * pow(crystal, 2.5), smoothstep(0.18, 0.75, r));
    float softDisc = exp(-r * r * 3.8) * starMask;
    float crispCore = exp(-r * r * 14.0);
    float edgeFade = 1.0 - smoothstep(0.72, 1.0, r);
    float a = clamp((softDisc * 0.86 + crispCore * 0.34) * edgeFade * v_color.a, 0.0, 0.92) * fogVis;
    if (a < 0.01) discard;
    vec3 col = mix(v_color.rgb, vec3(1.0, 1.0, 1.0), clamp(crispCore * 0.65, 0.0, 1.0));
    fragColor = effectColor(vec4(col, a), 1.0);
}
)GLSL";

constexpr const char* kVfxGroundVs = R"GLSL(
layout(location = 0) in vec2 a_corner;
layout(location = 1) in vec4 i_posRad;  // xyz=worldPos, w=radius
layout(location = 2) in vec4 i_anim;    // x=age, y=spin, z=thickness, w=seed
layout(location = 3) in vec4 i_color;   // rgba
layout(location = 4) in vec4 i_meta;    // x=kind, y=param0, z=param1, w=fogExempt

uniform mat4 u_viewProj;

out vec2 v_uv;
out vec4 v_anim;
out vec4 v_color;
out vec4 v_meta;
out vec3 v_worldPos;

void main() {
    float cs = cos(i_anim.y);
    float sn = sin(i_anim.y);
    vec2 rc = vec2(a_corner.x * cs - a_corner.y * sn, a_corner.x * sn + a_corner.y * cs) * i_posRad.w;
    vec3 wPos = vec3(i_posRad.x + rc.x, i_posRad.y, i_posRad.z + rc.y);
    if (i_meta.x == 5.0 && i_meta.y == 1.0 && i_meta.z > 0.0) {
        vec2 slope = vec2(mod(i_meta.z, 4096.0), floor(i_meta.z / 4096.0));
        wPos.y += dot(rc, (slope - 2048.0) / 1024.0);
    }
    gl_Position = u_viewProj * vec4(wPos, 1.0);
    v_uv = a_corner;
    v_anim = i_anim;
    v_color = i_color;
    v_meta = i_meta;
    v_worldPos = wPos;
}
)GLSL";

constexpr const char* kVfxGroundFs = R"GLSL(
in vec2 v_uv;
in vec4 v_anim;
in vec4 v_color;
in vec4 v_meta;
in vec3 v_worldPos;

uniform sampler2D u_fogTex;
uniform vec2 u_mapSize;
uniform int u_fogEnabled;
uniform int u_hyperrealism;
out vec4 fragColor;
vec4 effectColor(vec4 c, float energy) {
    if (u_hyperrealism != 0) c.rgb = pow(max(c.rgb,vec3(1e-5)),vec3(2.2))*energy;
    return c;
}

float gdHash(vec2 p) {
    vec2 q = fract(p * vec2(0.1031, 0.1030));
    q += dot(q, q.yx + 33.33);
    return fract((q.x + q.y) * q.x);
}
float gdNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(gdHash(i), gdHash(i + vec2(1.0, 0.0)), u.x),
               mix(gdHash(i + vec2(0.0, 1.0)), gdHash(i + vec2(1.0, 1.0)), u.x), u.y);
}

void main() {
    if (v_meta.w < 0.5 && (v_worldPos.x < 0.0 || v_worldPos.z < 0.0 || v_worldPos.x > u_mapSize.x || v_worldPos.z > u_mapSize.y)) discard;
    float fogVis = 1.0;
    if (u_fogEnabled != 0 && v_meta.w < 0.5) {
        fogVis = smoothstep(0.58, 0.88, texture(u_fogTex, clamp(v_worldPos.xz / u_mapSize, vec2(0.001), vec2(0.999))).r);
        if (fogVis < 0.01) discard;
    }

    float r = length(v_uv);
    if (r > 1.0) discard;
    float ang = atan(v_uv.y, v_uv.x);
    float age = v_anim.x;
    float thick = max(v_anim.z, 0.04);
    float seed = v_anim.w;
    float kind = v_meta.x;

    if (kind < 0.5) {
        // 0: Organic irregular charred blast scorch crater + molten ember glow
        float n1 = gdNoise(v_uv * 3.8 + vec2(seed * 7.1, seed * 3.3));
        float n2 = gdNoise(v_uv * 8.5 + vec2(n1 * 2.1, -seed * 5.7));
        float rr = r + (n1 - 0.5) * 0.30 + (n2 - 0.5) * 0.16;
        float soot = smoothstep(0.86, 0.16, rr);
        float a = clamp(soot * v_color.a, 0.0, 0.92) * fogVis;
        if (a < 0.01) discard;
        float ember = smoothstep(0.52, 0.12, rr) * smoothstep(0.42, 0.80, n2) * v_meta.y;
        vec3 col = mix(v_color.rgb, vec3(1.0, 0.42, 0.04), clamp(ember, 0.0, 1.0));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }
    if (kind < 1.5) {
        // 1: Expanding fiery supersonic shockwave ring
        float jag = (gdNoise(vec2(ang * 3.0 + seed * 5.0, r * 4.0)) - 0.5) * 0.12;
        float ring = exp(-pow((r - (0.78 + jag)) / thick, 2.0));
        float trail = smoothstep(0.28, 0.78, r) * (1.0 - smoothstep(0.82, 0.98, r)) * 0.38;
        float m = clamp(ring + trail, 0.0, 1.0);
        float a = m * v_color.a * fogVis;
        if (a < 0.01) discard;
        vec3 col = mix(v_color.rgb, vec3(1.0, 0.92, 0.52), clamp(ring * 0.78, 0.0, 1.0));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }
    if (kind < 2.5) {
        // 2: Crisp 3D xmarks ground target ring + bold X cross
        float ringR = mix(0.86, 0.52, clamp(age, 0.0, 1.0));
        float ring = smoothstep(0.11, 0.02, abs(r - ringR));
        vec2 ax = abs(vec2(v_uv.x + v_uv.y, v_uv.x - v_uv.y) * 0.70710678);
        float crossBar = smoothstep(0.12, 0.03, min(ax.x, ax.y)) * smoothstep(0.74, 0.62, max(ax.x, ax.y));
        float outline = max(smoothstep(0.17, 0.09, abs(r - ringR)),
                            smoothstep(0.18, 0.10, min(ax.x, ax.y)) * smoothstep(0.78, 0.66, max(ax.x, ax.y)));
        float core = max(ring, crossBar);
        float a = clamp(max(core, outline * 0.65) * v_color.a, 0.0, 0.96) * fogVis;
        if (a < 0.01) discard;
)GLSL" R"GLSL(
        vec3 col = mix(vec3(0.06, 0.04, 0.02), mix(v_color.rgb, vec3(1.0, 0.98, 0.85), core * 0.35), smoothstep(0.15, 0.65, core));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }
    if (kind < 3.5) {
        // 3: Instanced Power-Up ground glow ring (rotating 4-arc rune halo + soft core glow)
        float ring = exp(-pow((r - 0.76) / thick, 2.0));
        float arcMask = 0.55 + 0.45 * smoothstep(-0.2, 0.55, cos(ang * 4.0));
        float innerGlow = exp(-r * r * 3.2) * 0.36;
        float m = clamp(ring * arcMask + innerGlow, 0.0, 1.0);
        float a = m * v_color.a * fogVis;
        if (a < 0.01) discard;
        vec3 col = mix(v_color.rgb, vec3(1.0, 0.98, 0.88), clamp(ring * 0.45, 0.0, 1.0));
        fragColor = effectColor(vec4(col, a), 1.0);
        return;
    }
    if (kind < 4.5) {
        // 4: Concentric water splash rings (dsplash) with organic foam breakup
        float r1 = exp(-pow((r - 0.82) / max(0.05, thick * 0.85), 2.0));
        float r2 = exp(-pow((r - 0.48) / max(0.055, thick * 0.95), 2.0)) * 0.62;
        float foam = 0.70 + 0.30 * gdNoise(vec2(cos(ang) * 2.6 + seed * 9.0, sin(ang) * 2.6 + age * 2.5));
        float a = clamp((r1 + r2) * foam * v_color.a, 0.0, 0.88) * fogVis;
        if (a < 0.01) discard;
        fragColor = effectColor(vec4(v_color.rgb, a), 1.0);
        return;
    }

    if (kind < 5.5) {
        // 5: Golden morph / nectar drop floor halo (param0 <= 0.5) or crisp expanding energy shockwave ring (param0 > 0.5)
        if (v_meta.y > 0.5) {
            float dOuter = (r - 0.85) / thick;
            float ring = exp(-(dOuter * dOuter));
            float dInner = (r - 0.68) / (thick * 1.40);
            float innerRim = exp(-(dInner * dInner)) * 0.24;
            float shimmer = 0.84 + 0.16 * cos(ang * 8.0 + seed * 6.28318);
            float trail = smoothstep(0.52, 0.84, r) * (1.0 - smoothstep(0.87, 0.99, r)) * 0.14;
            float m = clamp(ring * shimmer + innerRim + trail, 0.0, 1.0);
            float a = m * v_color.a * fogVis;
            if (a < 0.01) discard;
            vec3 col = mix(v_color.rgb, vec3(1.0, 0.98, 0.90), clamp(ring * 0.36, 0.0, 1.0));
            fragColor = effectColor(vec4(col, a), 1.0);
            return;
        }
        float dHalo = (r - 0.68) / thick;
        float ring = exp(-(dHalo * dHalo));
        float fill = exp(-r * r * 2.8) * 0.52;
        float a = clamp((ring + fill) * v_color.a, 0.0, 0.96) * fogVis;
        if (a < 0.01) discard;
        fragColor = effectColor(vec4(mix(v_color.rgb, vec3(1.0, 0.99, 0.86), clamp(ring * 0.6 + fill * 0.4, 0.0, 1.0)), a), 1.0);
        return;
    }

    // 6: Gentle wind-swept ground snow drift puff / powdery landing wisp
    float n1 = gdNoise(v_uv * 2.8 + vec2(seed * 7.3 + age * 1.4, seed * 4.1));
    float rr = r + (n1 - 0.5) * 0.34;
    float wisp = smoothstep(0.96, 0.14, rr) * (0.65 + 0.35 * n1);
    float a = clamp(wisp * v_color.a, 0.0, 0.58) * fogVis;
    if (a < 0.01) discard;
    fragColor = effectColor(vec4(mix(v_color.rgb, vec3(0.96, 0.99, 1.0), clamp((1.0 - r) * 0.45, 0.0, 1.0)), a), 1.0);
}
)GLSL";

}  // namespace
