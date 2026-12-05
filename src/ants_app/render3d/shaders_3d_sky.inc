// Shared GLSL 330 Core / 300 ES shaders for physical Rayleigh+Mie atmospheric skybox with radiant sun,
// multi-layered drifting sunlit cumulus clouds, distant sunlit meadow horizon vista, and the seamless
// decorative grassy backyard perimeter apron surrounding playable map bounds (zero overlap with [0..W, 0..H]).
// Included strictly by renderer_3d.cpp (never carries a #version line; gl_shader.cpp prepends the platform header).

namespace {

constexpr const char* kAtmosphereSkyVs = R"GLSL(
out vec2 v_ndc;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_ndc = p * 2.0 - 1.0;
    gl_Position = vec4(v_ndc, 0.99999, 1.0);
}
)GLSL";

constexpr const char* kAtmosphereSkyFs = R"GLSL(
in vec2 v_ndc;
uniform vec3 u_camRight;
uniform vec3 u_camUp;
uniform vec3 u_camFwd;
uniform float u_tanHalfFov;
uniform float u_aspect;
uniform vec3 u_keyDir;
uniform float u_time;
uniform vec3 u_skyTop;
uniform vec3 u_skyHorizon;
out vec4 fragColor;

float skyHash(vec2 p) {
    vec2 q = fract(p * vec2(0.1031, 0.1030));
    q += dot(q, q.yx + 33.33);
    return fract((q.x + q.y) * q.x);
}

float skyNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(skyHash(i), skyHash(i + vec2(1.0, 0.0)), u.x),
               mix(skyHash(i + vec2(0.0, 1.0)), skyHash(i + vec2(1.0, 1.0)), u.x), u.y);
}

float cloudFbm(vec2 p) {
    mat2 rot = mat2(0.80, 0.60, -0.60, 0.80);
    float v = 0.56 * skyNoise(p);
    p = rot * p * 2.08 + vec2(7.3, 13.1);
    v += 0.29 * skyNoise(p);
    p = rot * p * 2.12 + vec2(3.7, 9.4);
    v += 0.15 * skyNoise(p);
    return v;
}

vec3 skyAces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 skyToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(max(c, 0.0), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

void main() {
    vec3 rayDir = normalize(u_camFwd
                            + v_ndc.x * (u_tanHalfFov * u_aspect) * u_camRight
                            + v_ndc.y * u_tanHalfFov * u_camUp);

    // Align atmospheric horizon gently behind the far edge of the sunlit miniature garden diorama
    float horY = clamp(u_camFwd.y * 0.72, -0.40, 0.0);
    vec3 skyRay = normalize(vec3(rayDir.x, rayDir.y - horY, rayDir.z));
    float elev = skyRay.y;
    float skyH = clamp(elev * 2.35, 0.0, 1.0);

    // Sun direction aligned to u_keyDir's exact compass azimuth at scenic sunlit golden-afternoon elevation
    vec3 sunDir = normalize(vec3(u_keyDir.x, max(0.16, u_keyDir.y * 0.26), u_keyDir.z));
    float sunCos = clamp(dot(skyRay, sunDir), -1.0, 1.0);
    vec2 rayHz = vec2(skyRay.x, skyRay.z);
    float rayHzLen = length(rayHz);
    vec2 rayHzN = (rayHzLen > 1e-4) ? (rayHz / rayHzLen) : vec2(0.0, -1.0);
    vec2 sunHz = vec2(sunDir.x, sunDir.z);
    float sunHzLen = length(sunHz);
    vec2 sunHzN = (sunHzLen > 1e-4) ? (sunHz / sunHzLen) : vec2(-0.8, -0.6);
    float sunAz = clamp(dot(rayHzN, sunHzN), -1.0, 1.0);

    // Physical Rayleigh gradient (rich cobalt-azure zenith -> vivid cerulean -> warm golden-peach horizon)
    vec3 zenithCol = mix(vec3(0.038, 0.190, 0.650), pow(max(u_skyTop, vec3(0.01)), vec3(2.2)) * 0.85, 0.20);
    vec3 midSkyCol = vec3(0.145, 0.440, 0.880);
    vec3 horCool = vec3(0.500, 0.700, 0.860);
    vec3 horWarm = vec3(0.980, 0.750, 0.480);
    vec3 horizonBase = mix(horCool, horWarm, pow(0.5 + 0.5 * sunAz, 2.2) * 0.58);
    vec3 fogLin = pow(max(u_skyHorizon, vec3(0.01)), vec3(2.2));
    horizonBase = mix(horizonBase, fogLin * vec3(1.04, 1.01, 0.96), 0.26);

    float rayleighT = pow(skyH, 0.50);
    vec3 skyCol = mix(horizonBase, midSkyCol, smoothstep(0.0, 0.36, rayleighT));
    skyCol = mix(skyCol, zenithCol, smoothstep(0.24, 0.95, rayleighT));

    // Warm horizon atmospheric scatter band (thicker optical airmass near elev == 0)
    float airmass = exp(-max(elev, 0.0) * 11.5);
    skyCol = mix(skyCol, mix(horizonBase, vec3(1.00, 0.82, 0.58), 0.40), airmass * 0.58);

    // Henyey-Greenstein Mie forward scattering: warm solar aureole + inner corona + crisp solar disc
    float g1 = 0.74;
    float mieBroad = (1.0 - g1 * g1) / pow(max(1.0 + g1 * g1 - 2.0 * g1 * sunCos, 0.08), 1.5);
    float g2 = 0.95;
    float mieTight = (1.0 - g2 * g2) / pow(max(1.0 + g2 * g2 - 2.0 * g2 * sunCos, 0.025), 1.5);
    float aboveHor = smoothstep(-0.04, 0.05, elev);
    skyCol += vec3(1.00, 0.80, 0.48) * mieBroad * 0.028 * aboveHor;
    skyCol += vec3(1.10, 0.92, 0.64) * mieTight * 0.018 * aboveHor;
    float sunDisc = smoothstep(0.9980, 0.9994, sunCos) * smoothstep(-0.01, 0.03, elev);
    skyCol += vec3(3.40, 2.85, 2.05) * sunDisc;

    // Multi-layered procedural drifting sunlit cumulus clouds + high wispy cirrus
    if (elev > 0.005) {
        vec2 domeUv = skyRay.xz / (elev + 0.145);
        vec2 wind1 = vec2(u_time * 0.024, u_time * 0.012);
        vec2 p1 = domeUv * 0.52 + wind1;
        float warp = skyNoise(p1 * 1.15 + vec2(4.1, 2.7)) - 0.5;
        float cBase = cloudFbm(p1 + vec2(warp * 0.55, -warp * 0.40));
        float cov = smoothstep(0.42, 0.74, cBase);
        float horizonFade = smoothstep(0.010, 0.125, elev);
        float alpha1 = cov * horizonFade * 0.92;

        if (alpha1 > 0.005) {
            // Directional sun self-shadowing sample along sun azimuth for sculpted billowing cloud tops
            vec2 sunStep = sunHzN * 0.20;
            float cSun = cloudFbm(p1 + sunStep + vec2(warp * 0.55, -warp * 0.40));
            float litTop = clamp(0.52 + (cBase - cSun) * 2.4 + smoothstep(0.52, 0.80, cBase) * 0.28, 0.0, 1.0);
            float silver = pow(max(sunCos, 0.0), 8.0) * (1.0 - cov * 0.55) * 0.72;
            vec3 cloudShadow = mix(vec3(0.32, 0.43, 0.66), horizonBase * 0.76, 0.30);
            vec3 cloudLit = vec3(1.14, 1.07, 0.95) + vec3(0.30, 0.20, 0.08) * pow(max(sunCos, 0.0), 3.0);
            vec3 cloudCol = mix(cloudShadow, cloudLit, litTop) + vec3(1.18, 1.00, 0.72) * silver;
            // Subtle atmospheric aerial tint on distant low clouds
            cloudCol = mix(horizonBase * 1.00, cloudCol, smoothstep(0.02, 0.18, elev));
            skyCol = mix(skyCol, cloudCol, alpha1);
        }

        // High airy sunlit cirrus wisps drifting faster at upper altitude
        vec2 p2 = domeUv * 0.82 + vec2(u_time * 0.038, -u_time * 0.016) + vec2(11.3, 5.9);
        float cirrus = smoothstep(0.58, 0.86, skyNoise(p2 * vec2(1.4, 0.65)) * 0.65 + skyNoise(p2 * 2.3) * 0.35);
        float cirrusA = cirrus * smoothstep(0.06, 0.24, elev) * 0.22;
        skyCol = mix(skyCol, vec3(1.06, 1.03, 0.98), cirrusA);
    }

    // Soft sunlit distant backyard / meadow hillside silhouette & warm atmospheric mist below horizon
    float az = atan(skyRay.z, skyRay.x);
    float ridgeFar = 0.024 + 0.018 * sin(az * 3.0 + 0.7) + 0.011 * sin(az * 7.0 - 1.4) + 0.006 * sin(az * 13.0 + 2.1);
    float ridgeNear = -0.008 + 0.013 * sin(az * 5.0 - 2.3) + 0.008 * cos(az * 11.0 + 0.8);
    float farMask = 1.0 - smoothstep(ridgeFar - 0.014, ridgeFar + 0.010, elev);
    float nearMask = 1.0 - smoothstep(ridgeNear - 0.014, ridgeNear + 0.010, elev);

    vec3 farHillCol = mix(vec3(0.30, 0.45, 0.32), horizonBase * vec3(0.95, 0.98, 0.92), 0.58);
    vec3 nearHillCol = mix(vec3(0.22, 0.39, 0.19), horizonBase * vec3(0.92, 0.96, 0.86), 0.42);
    nearHillCol *= 0.92 + 0.16 * (0.5 + 0.5 * sunAz);
    vec3 belowMist = mix(nearHillCol, fogLin * vec3(0.96, 1.00, 0.93), smoothstep(0.0, -0.26, elev));

    skyCol = mix(skyCol, farHillCol, farMask * 0.82);
    skyCol = mix(skyCol, belowMist, nearMask);

    vec3 outCol = skyToSrgb(skyAces(skyCol * 1.02));
    fragColor = vec4(outCol, 1.0);
}
)GLSL";

// Seamless decorative sunlit grassy backyard perimeter apron surrounding [0..u_mapSize] on all 4 sides.
// Generates 4 non-overlapping outer strips (24 vertices total) directly from gl_VertexID (zero VBO!).
constexpr const char* kMeadowApronVs = R"GLSL(
uniform mat4 u_viewProj;
uniform vec2 u_mapSize;
uniform float u_apronSpan;
out vec3 v_worldPos;

void main() {
    int quadId = gl_VertexID / 6;
    int corner = gl_VertexID % 6;
    vec2 uv;
    if (corner == 0 || corner == 3) uv = vec2(0.0, 0.0);
    else if (corner == 1) uv = vec2(1.0, 1.0);
    else if (corner == 2) uv = vec2(1.0, 0.0);
    else if (corner == 4) uv = vec2(0.0, 1.0);
    else uv = vec2(1.0, 1.0);

    float W = u_mapSize.x;
    float H = u_mapSize.y;
    float S = u_apronSpan;
    vec2 xRange;
    vec2 zRange;
    if (quadId == 0) {
        // North strip
        xRange = vec2(-S, W + S);
        zRange = vec2(-S, 0.0);
    } else if (quadId == 1) {
        // South strip
        xRange = vec2(-S, W + S);
        zRange = vec2(H, H + S);
    } else if (quadId == 2) {
        // West strip
        xRange = vec2(-S, 0.0);
        zRange = vec2(0.0, H);
    } else {
        // East strip
        xRange = vec2(W, W + S);
        zRange = vec2(0.0, H);
    }

    vec2 xz = vec2(mix(xRange.x, xRange.y, uv.x), mix(zRange.x, zRange.y, uv.y));
    vec3 wp = vec3(xz.x, -0.002, xz.y);
    v_worldPos = wp;
    gl_Position = u_viewProj * vec4(wp, 1.0);
}
)GLSL";

constexpr const char* kMeadowApronFs = R"GLSL(
in vec3 v_worldPos;
uniform vec2 u_mapSize;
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

float maHash(vec2 p) {
    vec2 q = fract(p * vec2(0.1031, 0.1030));
    q += dot(q, q.yx + 33.33);
    return fract((q.x + q.y) * q.x);
}

float maNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return mix(mix(maHash(i), maHash(i + vec2(1.0, 0.0)), u.x),
               mix(maHash(i + vec2(0.0, 1.0)), maHash(i + vec2(1.0, 1.0)), u.x), u.y);
}

vec3 maAces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 maToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(max(c, 0.0), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

void main() {
    vec2 p = v_worldPos.xz;
    vec2 outDelta = max(max(-p, p - u_mapSize), vec2(0.0));
    float borderDist = length(outDelta);

    float fw = max(length(fwidth(p)), 1e-4);
    float aaFine = 1.0 - smoothstep(0.08, 0.28, fw);
    float aaMed = 1.0 - smoothstep(0.18, 0.62, fw);

    // Silky rotated multi-octave sunlit backyard meadow turf (zero grid alignment at any zoom!)
    mat2 r1 = mat2(0.80, 0.60, -0.60, 0.80);
    mat2 r2 = mat2(0.54, -0.84, 0.84, 0.54);
    vec2 p1 = r1 * p;
    vec2 p2 = r2 * p;
    float broad = maNoise(p1 * 0.075 + vec2(3.7, 8.1));
    float sweep = maNoise(p2 * 0.19 + vec2(broad * 0.9, -broad * 0.7) + vec2(11.4, 2.3));
    float macro = broad * 0.58 + sweep * 0.42;
    float clump = maNoise(p1 * 0.58 + vec2(sweep * 1.1, 4.9));
    float tuft = mix(0.5, maNoise(p2 * 1.75 + vec2(clump * 0.9, -sweep * 0.8)), aaMed);
    float blades = mix(0.5, maNoise((p1 * vec2(5.2, 7.6)) + vec2(tuft * 0.7, 4.2)), aaFine);

    vec3 deepGrass = vec3(0.056, 0.155, 0.032);
    vec3 lushGrass = vec3(0.118, 0.258, 0.052);
    vec3 warmSunGrass = vec3(0.198, 0.318, 0.068);
    vec3 cloverTint = vec3(0.074, 0.212, 0.056);

    vec3 albedo = mix(deepGrass, lushGrass, clamp(macro * 0.68 + clump * 0.32, 0.0, 1.0));
    albedo = mix(albedo, warmSunGrass, smoothstep(0.46, 0.84, broad * 0.58 + clump * 0.42) * 0.44);
    albedo = mix(albedo, cloverTint, smoothstep(0.52, 0.80, sweep * 0.6 + clump * 0.4) * 0.30);
    albedo *= (0.91 + 0.18 * tuft) * (0.95 + 0.10 * blades);

    // Sparse, organic meadow-clustered sunlit buttercup/daisy flecks (never a uniform grid!)
    if (aaMed > 0.05 && borderDist > 1.8) {
        float patchMask = smoothstep(0.62, 0.82, sweep * 0.65 + clump * 0.35);
        if (patchMask > 0.02) {
            vec2 fp = p2 * 0.95;
            vec2 fCell = floor(fp);
            vec2 fLoc = fract(fp) - 0.5;
            float fRnd = maHash(fCell + vec2(19.3, 41.7));
            if (fRnd > 0.78) {
                vec2 jitter = (vec2(maHash(fCell + vec2(5.1, 2.9)), maHash(fCell + vec2(13.7, 8.3))) - 0.5) * 0.62;
                float fd = length(fLoc - jitter);
                float dotM = smoothstep(0.11, 0.04, fd) * patchMask * aaMed;
                vec3 petalCol = (fRnd > 0.89) ? vec3(0.76, 0.64, 0.16) : vec3(0.74, 0.76, 0.70);
                albedo = mix(albedo, petalCol, dotM * 0.52);
            }
        }
    }

    // Crisp, tasteful playable-arena perimeter garden border (recessed dark soil furrow + beveled turf lip)
    float furrow = exp(-pow((borderDist - 0.08) / 0.10, 2.0));
    float innerAo = smoothstep(0.65, 0.0, borderDist);
    float outerLip = exp(-pow((borderDist - 0.28) / 0.15, 2.0));
    albedo = mix(albedo, vec3(0.075, 0.054, 0.038), furrow * 0.84);
    albedo *= (1.0 - innerAo * 0.24);
    albedo *= (1.0 + outerLip * 0.10);

    // Synchronized rotated drifting sunlit cloud shadows & warm sunbeams matching playable terrain
    vec2 cloudP = r1 * (p * 0.046) - vec2(u_time * 0.030, u_time * 0.017);
    float cA = maNoise(cloudP);
    float cB = maNoise(r2 * cloudP * 2.05 + vec2(5.7, 11.3));
    float cloudLit = smoothstep(0.32, 0.74, cA * 0.66 + cB * 0.34);
    float sunMod = mix(0.78, 1.14, cloudLit);
    vec3 sunTint = mix(vec3(0.91, 0.96, 1.08), vec3(1.07, 1.01, 0.91), cloudLit);

    vec3 N = normalize(vec3((tuft - 0.5) * 0.12 + (clump - 0.5) * 0.08, 1.0, (blades - 0.5) * 0.12));
    float NoL = max(dot(N, u_keyDir), 0.0);
    float NoF = max(dot(N, u_fillDir), 0.0);
    float keyNorm = max(u_keyDir.y, 0.28);
    vec3 lit = albedo * (u_keyColor * sunTint * (NoL / keyNorm) * sunMod * 0.285
                         + u_skyColor * 0.215 * u_lightMix.x
                         + u_fillColor * NoF * 0.14);

    // Gentle calm depth vignette far outside the playable border in gameplay mode so the arena stays focal
    if (u_flyoverFog.a <= 0.001) {
        float farCalm = smoothstep(5.0, 34.0, borderDist);
        lit = mix(lit, lit * vec3(0.82, 0.89, 0.86), farCalm * 0.42);
    }

    vec3 outCol = maToSrgb(maAces(lit * 1.06 * u_lightMix.z));
    float outAlpha = 1.0;
    if (u_flyoverFog.a > 0.001) {
        float camDist = length(v_worldPos - u_cameraPos);
        float distHaze = smoothstep(u_flyoverFogDist.x, u_flyoverFogDist.y, camDist);
        float outerFade = 1.0 - smoothstep(3.5, 13.5, borderDist);
        float haze = clamp(distHaze * 0.82, 0.0, 1.0) * u_flyoverFog.a;
        outCol = mix(outCol, u_flyoverFog.rgb, haze);
        outAlpha = outerFade * (1.0 - smoothstep(u_flyoverFogDist.y * 0.72, u_flyoverFogDist.y * 1.08, camDist) * 0.85);
        if (outAlpha < 0.01) discard;
    }
    fragColor = vec4(outCol, outAlpha);
}
)GLSL";

}  // namespace
