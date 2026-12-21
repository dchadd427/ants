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
uniform int u_hyperrealism;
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
)GLSL" R"GLSL(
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

    vec3 outCol = u_hyperrealism != 0 ? skyCol * 1.02 : skyToSrgb(skyAces(skyCol * 1.02));
    fragColor = vec4(outCol, 1.0);
}
)GLSL";

// Start-Menu-only diurnal Rayleigh+Mie atmospheric skybox with multi-zone limb-darkened sun,
// 3 dome-projected cloud layers with directional sun self-shadowing & silver/gold/rose rims,
// twilight stars, and a 360-degree seamless 3-tier macro-clustered distant city skyline with
// 3D sunlit/shadowed facets, anti-aliased glass/spandrel facades, iconic silhouettes, distant
// harbor bridges, warm twilight windows & crown lighting, and progressive atmospheric mist.
// OpenGL 3.3 Core and WebGL2 (GLSL ES 300 es) compatible; 0 textures, 0 extra draw calls.
constexpr const char* kStartBackdropSkyFs = R"GLSL(
in vec2 v_ndc;
uniform vec3 u_camRight;
uniform vec3 u_camUp;
uniform vec3 u_camFwd;
uniform float u_tanHalfFov;
uniform float u_aspect;
uniform float u_time;
uniform int u_quality;
uniform vec3 u_skyHorizon;
uniform vec3 u_zenithColor;
uniform vec3 u_midSkyColor;
uniform vec3 u_horizonCool;
uniform vec3 u_horizonWarm;
uniform vec3 u_sunDir;
uniform vec3 u_sunColor;
uniform vec3 u_cloudLit;
uniform vec3 u_cloudShadow;
uniform vec3 u_cloudRim;
uniform vec3 u_cityFarColor;
uniform vec3 u_cityNearColor;
uniform vec3 u_hillColor;
uniform vec4 u_atmosphere;
uniform int u_hyperrealism;
out vec4 fragColor;

const float kStartSkyTau = 6.28318530718;

float sbHash(vec2 p) {
    vec2 q = fract(p * vec2(0.1031, 0.1030));
    q += dot(q, q.yx + 33.33);
    return fract((q.x + q.y) * q.x);
}

float sbNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(sbHash(i), sbHash(i + vec2(1.0, 0.0)), u.x),
               mix(sbHash(i + vec2(0.0, 1.0)), sbHash(i + vec2(1.0, 1.0)), u.x), u.y);
}

float sbFbmCloud(vec2 p, int quality) {
    mat2 rot = mat2(0.80, 0.60, -0.60, 0.80);
    float n0 = sbNoise(p);
    float v = 0.54 * n0;
    p = rot * p * 2.04 + vec2(7.3, 13.1);
    v += 0.27 * sbNoise(p);
    if (quality >= 1) {
        p = rot * p * 2.12 + vec2(3.7, 9.4);
        v += 0.13 * sbNoise(p);
    }
#ifndef ANTS_WEBGL
    const int kFineCloudQ = 2;
#else
    const int kFineCloudQ = 2;
#endif
    if (quality >= kFineCloudQ) {
        p = rot * p * 2.08 + vec2(11.1, 5.3);
        v += 0.06 * sbNoise(p);
    }
    // Expand FBM contrast so puffy cumulus billows separate cleanly from open blue/starry sky
    return clamp((v - 0.50) * 1.65 + 0.50, 0.0, 1.0);
}

float sbWrapDist(float a, float b) {
    float d = abs(a - b);
    return min(d, 1.0 - d);
}

float sbWrapSigned(float a, float b) {
    float d = fract(a - b + 0.5) - 0.5;
    return d;
}

float sbCityEnvelope(float uAngle) {
    // Primary hero downtown cluster at uAngle=0.562 (-157.7 deg: open central vista on frame 1)
    float d0 = sbWrapDist(uAngle, 0.562);
    float c0 = exp(-(d0 * d0) / (2.0 * 0.052 * 0.052));
    // Secondary midtown cluster and tertiary uptown cluster around the 360-degree horizon
    float d1 = sbWrapDist(uAngle, 0.215);
    float c1 = 0.86 * exp(-(d1 * d1) / (2.0 * 0.042 * 0.042));
    float d2 = sbWrapDist(uAngle, 0.885);
    float c2 = 0.80 * exp(-(d2 * d2) / (2.0 * 0.038 * 0.038));
    float skirt = 0.18 * exp(-(d0 * d0) / (2.0 * 0.125 * 0.125))
                + 0.12 * exp(-(d1 * d1) / (2.0 * 0.105 * 0.105))
                + 0.10 * exp(-(d2 * d2) / (2.0 * 0.095 * 0.095));
    return clamp(max(max(c0, c1), c2) + skirt, 0.0, 1.0);
}

struct SbCityHit {
    float mask;
    float facetLit;
    float cornerEdge;
    float facadeBand;
    float glassSheen;
    float rimWeight;
    float matTint;
    float winLit;
    float winTemp;
    float crownGlow;
    float beacon;
};

SbCityHit sbEmptyCityHit() {
    return SbCityHit(0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.5, 0.0, 0.5, 0.0, 0.0);
}
)GLSL" R"GLSL(
// Evaluates one 360-degree seamless architectural skyline tier with 3D sunlit/shadowed facets,
// band-limited glass/spandrel facade detail, varied silhouettes, and dusk/twilight lighting.
// tierRole: 0 = far downtown core, 1 = mid primary skyscrapers, 2 = near parkside mid-rises.
SbCityHit sbEvalCityTier(float uAngle, float elev, float baseElev, float dAz, float dEl,
                         float cellCount, float maxHeight, float tierSeed, int tierRole,
                         vec2 rayHzN, vec2 sunHzN, float sunDiscStr, float cityLights, float t) {
    if (elev > baseElev + maxHeight * 1.36 || elev < baseElev - 0.035) {
        return sbEmptyCityHit();
    }

    float pos = fract(uAngle) * cellCount;
    float cell = mod(floor(pos), cellCount);
    float fx = fract(pos);
    float cellU = (cell + 0.5) / cellCount;
    float env = sbCityEnvelope(cellU);
    if (tierRole == 2) {
        env = clamp(pow(max(env, 0.0), 0.72) * 1.05, 0.0, 1.0);
    }
    if (env < 0.045) {
        return sbEmptyCityHit();
    }

    float hRnd = sbHash(vec2(cell, tierSeed + 1.3));
    float wRnd = sbHash(vec2(cell, tierSeed + 7.9));
    float roofRnd = sbHash(vec2(cell, tierSeed + 19.4));
    float offRnd = sbHash(vec2(cell, tierSeed + 31.7));
    float styleRnd = sbHash(vec2(cell, tierSeed + 53.1));
    float yawRnd = sbHash(vec2(cell, tierSeed + 71.9));

    float spireBoost = 1.0;
    float halfW = mix(0.35, 0.47, wRnd);
    if (tierRole == 0) {
        spireBoost = (hRnd > 0.68 && env > 0.42) ? (1.18 + 0.16 * roofRnd) : 1.0;
        halfW = mix(0.31, 0.45, wRnd);
    } else if (tierRole == 1) {
        spireBoost = (hRnd > 0.75 && env > 0.46) ? (1.12 + 0.11 * roofRnd) : 1.0;
        halfW = mix(0.35, 0.47, wRnd);
    } else {
        spireBoost = (roofRnd > 0.90 && env > 0.34) ? 1.30 : 1.0;
        halfW = mix(0.38, 0.48, wRnd);
    }

    float bldgH = maxHeight * env * (0.38 + 0.62 * pow(hRnd, 0.80)) * spireBoost;
    float present = smoothstep(0.045, 0.15, env) * step(0.05, hRnd + env * 0.58);
    if (present < 0.01 || bldgH < 0.004) {
        return sbEmptyCityHit();
    }

    float cx = 0.50 + (offRnd - 0.5) * max(0.94 - 2.0 * halfW, 0.0);
    float dx = fx - cx;
    float localX = abs(dx);
    float aaX = max(dAz * (cellCount / kStartSkyTau) * 1.12, 0.012);
    float aaY = max(dEl * 1.12, 0.00065);

    // Architectural silhouette evaluation (tracks activeHalfW so 3D corner + windows fit setbacks/tapers)
    float mainH = bldgH;
    float mask = 0.0;
    float wallMask = 0.0;
    float activeHalfW = halfW;
    float rimWeight = 0.0;
    float crownGlow = 0.0;
    float beacon = 0.0;
    float winUpperLimit = baseElev + bldgH;
    float clockGlow = 0.0;
    bool isClockTower = (tierRole == 2 && roofRnd > 0.90 && bldgH > maxHeight * 0.36);

    if (isClockTower) {
        // Parkside historic campanile / clock tower with tapered cupola spire
        float ctHalfW = halfW * 0.66;
        float shaftTop = baseElev + bldgH * 0.78;
        float capTop = baseElev + bldgH * 1.04;
        float sX = 1.0 - smoothstep(ctHalfW - aaX, ctHalfW + aaX, localX);
        float sY = 1.0 - smoothstep(shaftTop - aaY, shaftTop + aaY, elev);
        mask = sX * sY;
        wallMask = mask;
        activeHalfW = ctHalfW;
        winUpperLimit = shaftTop - 0.002;
        if (elev > shaftTop - aaY && elev < capTop + aaY) {
)GLSL" R"GLSL(
            float uCap = clamp((elev - shaftTop) / max(capTop - shaftTop, 0.002), 0.0, 1.0);
            float capHW = mix(ctHalfW * 0.92, 0.025, uCap);
            float cX = 1.0 - smoothstep(capHW - aaX, capHW + aaX, localX);
            float cY = 1.0 - smoothstep(capTop - aaY, capTop + aaY, elev);
            float capM = cX * cY * smoothstep(shaftTop - aaY, shaftTop + aaY, elev);
            mask = max(mask, capM);
            if (elev > shaftTop) activeHalfW = max(capHW, 0.04);
        }
        rimWeight = smoothstep(shaftTop - aaY * 4.5, shaftTop, elev) * sX * 0.85;
        // Glowing warm clock dial centered in upper belfry
        if (cityLights > 0.08) {
            float dCx = dx * (kStartSkyTau / cellCount);
            float dCy = elev - (baseElev + bldgH * 0.68);
            float dClock = sqrt(dCx * dCx + dCy * dCy);
            float dialR = max(ctHalfW * 0.42 * (kStartSkyTau / cellCount), dEl * 1.4);
            clockGlow = (1.0 - smoothstep(dialR * 0.55, dialR * 1.15, dClock)) * smoothstep(0.08, 0.65, cityLights);
        }
    } else if (tierRole <= 1 && roofRnd > 0.74) {
        // Multi-step Art-Deco ziggurat skyscraper (2 setbacks + tapered pinnacle + optional needle spire)
        float t1Top = baseElev + bldgH * 0.68;
        float t2Top = baseElev + bldgH * 0.86;
        float t3Top = baseElev + bldgH * 1.00;
        float hw2 = halfW * 0.68;
        float hw3 = halfW * 0.40;

        float m1 = (1.0 - smoothstep(halfW - aaX, halfW + aaX, localX)) * (1.0 - smoothstep(t1Top - aaY, t1Top + aaY, elev));
        float m2 = (1.0 - smoothstep(hw2 - aaX, hw2 + aaX, localX)) * (1.0 - smoothstep(t2Top - aaY, t2Top + aaY, elev));
        float m3 = (1.0 - smoothstep(hw3 - aaX, hw3 + aaX, localX)) * (1.0 - smoothstep(t3Top - aaY, t3Top + aaY, elev));
        mask = max(m1, max(m2, m3));
        wallMask = mask;
        if (elev > t2Top) activeHalfW = hw3;
        else if (elev > t1Top) activeHalfW = hw2;
        winUpperLimit = t3Top - 0.0025;

        // Subtle parapet rim highlights on every setback ledge
        float ledge1 = smoothstep(t1Top - aaY * 4.0, t1Top, elev) * (1.0 - smoothstep(t1Top, t1Top + aaY * 1.5, elev)) * m1;
        float ledge2 = smoothstep(t2Top - aaY * 4.0, t2Top, elev) * (1.0 - smoothstep(t2Top, t2Top + aaY * 1.5, elev)) * m2;
        float ledge3 = smoothstep(t3Top - aaY * 5.0, t3Top, elev) * m3;
        rimWeight = clamp(ledge1 * 0.75 + ledge2 * 0.85 + ledge3 * 1.0, 0.0, 1.0);
        if (styleRnd > 0.38) {
            crownGlow = (ledge2 * 0.45 + ledge3 * 0.95) * smoothstep(0.12, 0.85, cityLights);
        }

        // Tall needle spire + twinkling red aviation beacon
        if (roofRnd > 0.84 && bldgH > maxHeight * 0.48) {
            float spTop = baseElev + bldgH + maxHeight * (0.14 + 0.11 * hRnd);
            float spHalfW = max(0.026, aaX * 0.82);
            float spX = 1.0 - smoothstep(spHalfW - aaX * 0.55, spHalfW + aaX * 0.85, localX);
            float spY = 1.0 - smoothstep(spTop - aaY, spTop + aaY, elev);
            float spFade = clamp(0.026 / spHalfW, 0.35, 1.0);
            mask = max(mask, spX * spY * spFade);
            if (cityLights > 0.14) {
                float dxAng = dx * (kStartSkyTau / cellCount);
                float dyEl = elev - spTop;
                float dTip = sqrt(dxAng * dxAng + dyEl * dyEl);
                float pulse = 0.55 + 0.45 * sin(t * 2.2 + cell * 2.13 + tierSeed);
)GLSL" R"GLSL(
                beacon = exp(-dTip * 540.0) * pulse * smoothstep(0.14, 0.72, cityLights);
            }
        }
    } else if (tierRole <= 1 && roofRnd > 0.56) {
        // Tapered pyramid / obelisk glass crown skyscraper (modern landmark spire)
        float shaftTop = baseElev + bldgH * 0.76;
        float pyrTop = baseElev + bldgH * 1.05;
        float m1 = (1.0 - smoothstep(halfW - aaX, halfW + aaX, localX)) * (1.0 - smoothstep(shaftTop - aaY, shaftTop + aaY, elev));
        mask = m1;
        wallMask = m1;
        winUpperLimit = shaftTop + bldgH * 0.16;
        if (elev > shaftTop - aaY && elev < pyrTop + aaY) {
            float uPyr = clamp((elev - shaftTop) / max(pyrTop - shaftTop, 0.002), 0.0, 1.0);
            float pyrHW = mix(halfW * 0.92, halfW * 0.11, uPyr);
            float pX = 1.0 - smoothstep(pyrHW - aaX, pyrHW + aaX, localX);
            float pY = 1.0 - smoothstep(pyrTop - aaY, pyrTop + aaY, elev);
            float mP = pX * pY * smoothstep(shaftTop - aaY, shaftTop + aaY, elev);
            mask = max(mask, mP);
            wallMask = max(wallMask, mP * (1.0 - smoothstep(0.60, 0.85, uPyr)));
            if (elev > shaftTop) {
                activeHalfW = max(pyrHW, 0.05);
                if (styleRnd > 0.42) {
                    crownGlow = mP * smoothstep(0.28, 0.92, uPyr) * 0.62 * smoothstep(0.12, 0.85, cityLights);
                }
            }
        }
        rimWeight = smoothstep(shaftTop - aaY * 4.5, shaftTop, elev) * m1 * 0.75 +
                    smoothstep(pyrTop - aaY * 6.0, pyrTop, elev) * mask * 0.85;
        if (styleRnd > 0.58 && bldgH > maxHeight * 0.52) {
            float spTop = pyrTop + maxHeight * 0.10;
            float spHalfW = max(0.024, aaX * 0.80);
            float spX = 1.0 - smoothstep(spHalfW - aaX * 0.55, spHalfW + aaX * 0.85, localX);
            float spY = 1.0 - smoothstep(spTop - aaY, spTop + aaY, elev);
            mask = max(mask, spX * spY * clamp(0.024 / spHalfW, 0.35, 1.0));
            if (cityLights > 0.18) {
                float dxAng = dx * (kStartSkyTau / cellCount);
                float dyEl = elev - spTop;
                float dTip = sqrt(dxAng * dxAng + dyEl * dyEl);
                float pulse = 0.55 + 0.45 * sin(t * 1.9 + cell * 3.17 + tierSeed);
                beacon = exp(-dTip * 560.0) * pulse * smoothstep(0.18, 0.74, cityLights);
            }
        }
    } else if (roofRnd > 0.36) {
        // Slanted / chamfered modernist glass blade tower with angled parapet
        float slopeDir = (offRnd > 0.5) ? 1.0 : -1.0;
        float slopeT = clamp(slopeDir * dx / max(halfW, 0.10), -1.0, 1.0);
        float slopeTop = baseElev + bldgH * (0.90 + 0.13 * slopeT);
        float bX = 1.0 - smoothstep(halfW - aaX, halfW + aaX, localX);
        float bY = 1.0 - smoothstep(slopeTop - aaY, slopeTop + aaY, elev);
        mask = bX * bY;
        wallMask = mask;
        winUpperLimit = slopeTop - 0.0025;
        rimWeight = smoothstep(slopeTop - aaY * 4.5, slopeTop, elev) * mask * 0.95;
        if (tierRole <= 1 && styleRnd > 0.48) {
            crownGlow = smoothstep(slopeTop - 0.0055, slopeTop - 0.0008, elev) * mask * 0.70 * smoothstep(0.12, 0.85, cityLights);
        }
        if (tierRole <= 1 && styleRnd > 0.66 && bldgH > maxHeight * 0.50) {
            float mastX = slopeDir * halfW * 0.46;
            float mastTop = baseElev + bldgH * 1.01 + maxHeight * 0.12;
)GLSL" R"GLSL(
            float spHalfW = max(0.024, aaX * 0.80);
            float spX = 1.0 - smoothstep(spHalfW - aaX * 0.55, spHalfW + aaX * 0.85, abs(dx - mastX));
            float spY = 1.0 - smoothstep(mastTop - aaY, mastTop + aaY, elev);
            mask = max(mask, spX * spY * clamp(0.024 / spHalfW, 0.35, 1.0));
        }
    } else if (tierRole <= 1 && roofRnd > 0.22 && bldgH > maxHeight * 0.46) {
        // Twin-mast broadcast skyscraper (monolith + stepped top + twin symmetric antennas)
        float t1Top = baseElev + bldgH * 0.90;
        float t2Top = baseElev + bldgH;
        float hw2 = halfW * 0.72;
        float m1 = (1.0 - smoothstep(halfW - aaX, halfW + aaX, localX)) * (1.0 - smoothstep(t1Top - aaY, t1Top + aaY, elev));
        float m2 = (1.0 - smoothstep(hw2 - aaX, hw2 + aaX, localX)) * (1.0 - smoothstep(t2Top - aaY, t2Top + aaY, elev));
        mask = max(m1, m2);
        wallMask = mask;
        if (elev > t1Top) activeHalfW = hw2;
        winUpperLimit = t2Top - 0.0025;
        rimWeight = clamp(smoothstep(t1Top - aaY * 4.0, t1Top, elev) * m1 * 0.70 +
                          smoothstep(t2Top - aaY * 4.5, t2Top, elev) * m2 * 0.95, 0.0, 1.0);
        crownGlow = smoothstep(t2Top - 0.0045, t2Top - 0.0005, elev) * m2 * 0.65 * smoothstep(0.14, 0.86, cityLights);

        float mastOff = halfW * 0.34;
        float mastTop = t2Top + maxHeight * (0.14 + 0.07 * styleRnd);
        float spHalfW = max(0.024, aaX * 0.80);
        float spX1 = 1.0 - smoothstep(spHalfW - aaX * 0.55, spHalfW + aaX * 0.85, abs(dx + mastOff));
        float spX2 = 1.0 - smoothstep(spHalfW - aaX * 0.55, spHalfW + aaX * 0.85, abs(dx - mastOff));
        float spY = 1.0 - smoothstep(mastTop - aaY, mastTop + aaY, elev);
        float spFade = clamp(0.024 / spHalfW, 0.35, 1.0);
        mask = max(mask, max(spX1, spX2) * spY * spFade);
        if (cityLights > 0.14) {
            float dxA1 = (dx + mastOff) * (kStartSkyTau / cellCount);
            float dxA2 = (dx - mastOff) * (kStartSkyTau / cellCount);
            float dyEl = elev - mastTop;
            float dTip = min(sqrt(dxA1 * dxA1 + dyEl * dyEl), sqrt(dxA2 * dxA2 + dyEl * dyEl));
            float pulse = 0.52 + 0.48 * sin(t * 2.4 + cell * 1.73 + tierSeed);
            beacon = exp(-dTip * 540.0) * pulse * smoothstep(0.14, 0.72, cityLights);
        }
    } else {
        // Classic block + asymmetric rooftop HVAC mechanical penthouse (+ water tower on near roofs)
        mainH = bldgH * 0.90;
        float mainTop = baseElev + mainH;
        float pentTop = baseElev + bldgH;
        float pentOff = (styleRnd - 0.5) * halfW * 0.42;
        float pentHW = halfW * 0.36;

        float m1 = (1.0 - smoothstep(halfW - aaX, halfW + aaX, localX)) * (1.0 - smoothstep(mainTop - aaY, mainTop + aaY, elev));
        float mP = (1.0 - smoothstep(pentHW - aaX, pentHW + aaX, abs(dx - pentOff))) *
                   (1.0 - smoothstep(pentTop - aaY, pentTop + aaY, elev));
        mask = max(m1, mP);
        wallMask = m1;
        winUpperLimit = mainTop - 0.0022;
        rimWeight = clamp(smoothstep(mainTop - aaY * 4.2, mainTop, elev) * m1 * 0.85 +
                          smoothstep(pentTop - aaY * 3.5, pentTop, elev) * mP * 0.65, 0.0, 1.0);

        // Iconic parkside rooftop wooden water tower (tank + conical cap on narrow pedestal)
        if (tierRole == 2 && roofRnd < 0.28 && bldgH > maxHeight * 0.24) {
)GLSL" R"GLSL(
            float wtOff = -sign(pentOff + 0.001) * halfW * 0.44;
            float wtX = abs(dx - wtOff);
            float legTop = mainTop + 0.0026;
            float tankTop = legTop + 0.0044;
            float coneTop = tankTop + 0.0026;
            float tankHW = max(halfW * 0.14, aaX * 1.15);
            float legHW = tankHW * 0.55;
            float mLeg = (1.0 - smoothstep(legHW - aaX, legHW + aaX, wtX)) *
                         smoothstep(mainTop - aaY, mainTop + aaY, elev) * (1.0 - smoothstep(legTop - aaY, legTop + aaY, elev));
            float mTank = (1.0 - smoothstep(tankHW - aaX, tankHW + aaX, wtX)) *
                          smoothstep(legTop - aaY, legTop + aaY, elev) * (1.0 - smoothstep(tankTop - aaY, tankTop + aaY, elev));
            float uCone = clamp((elev - tankTop) / max(coneTop - tankTop, 0.001), 0.0, 1.0);
            float coneHW = mix(tankHW * 1.12, 0.012, uCone);
            float mCone = (1.0 - smoothstep(coneHW - aaX, coneHW + aaX, wtX)) *
                          smoothstep(tankTop - aaY, tankTop + aaY, elev) * (1.0 - smoothstep(coneTop - aaY, coneTop + aaY, elev));
            mask = max(mask, max(mLeg, max(mTank, mCone)));
        }
    }

    mask *= present;
    if (mask < 0.004 && beacon < 0.004) {
        return sbEmptyCityHit();
    }
)GLSL" R"GLSL(
    // 3D sunlit vs shadowed building facets split cleanly along off-center vertical corner ridge
    float phi = (yawRnd < 0.5) ? mix(0.30, 0.56, yawRnd * 2.0) : mix(1.01, 1.27, (yawRnd - 0.5) * 2.0);
    float cPhi = cos(phi);
    float sPhi = sin(phi);
    float cornerPos = cPhi / (cPhi + sPhi);
    float bx = clamp((dx + activeHalfW) / max(2.0 * activeHalfW, 0.04), 0.0, 1.0);
    float cornerAA = clamp(aaX / max(2.0 * activeHalfW, 0.04), 0.016, 0.13);
    float faceSide = smoothstep(cornerPos - cornerAA, cornerPos + cornerAA, bx);

    vec2 rightHz = vec2(-rayHzN.y, rayHzN.x);
    vec2 nLeft = -rayHzN * cPhi - rightHz * sPhi;
    vec2 nRight = -rayHzN * sPhi + rightHz * cPhi;
    vec2 faceN = normalize(mix(nLeft, nRight, faceSide));

    float NoV = clamp(-dot(rayHzN, faceN), 0.12, 1.0);
    float faceSun = dot(faceN, sunHzN);
    vec2 reflHz = normalize(rayHzN - 2.0 * dot(rayHzN, faceN) * faceN);
    float reflSun = clamp(dot(reflHz, sunHzN), -1.0, 1.0);
    float fresnel = 0.14 + 0.86 * pow(1.0 - NoV, 2.2);

    // Physical direct sun + grazing sky/sun Fresnel reflection so backlit AND side-lit towers read as crisp 3D volume
    float directWrap = clamp(faceSun * 0.65 + 0.52, 0.0, 1.0);
    float grazeReflect = pow(clamp(reflSun * 0.5 + 0.5, 0.0, 1.0), 1.85) * fresnel;
    float facetRaw = clamp(directWrap * 0.68 + grazeReflect * 1.55, 0.0, 1.0);
    float facetLit = smoothstep(0.04, 0.72, facetRaw);
    float cornerEdge = exp(-abs(bx - cornerPos) / max(cornerAA * 1.55, 0.020)) * wallMask;

    float sideRim = smoothstep(activeHalfW * 0.72, activeHalfW, localX) * mask;
    rimWeight = clamp(max(rimWeight, sideRim * 0.75), 0.0, 1.0);

    // Subtle band-limited architectural facade detail across ALL times of day (zero moire!)
    float facadeBand = 0.0;
    float glassSheen = 0.0;
    float winLit = clockGlow * 1.35;
    float winTemp = styleRnd;

    if (wallMask > 0.15 && elev > baseElev + 0.002 && elev < winUpperLimit) {
        float faceSpan = (faceSide < 0.5) ? cornerPos : (1.0 - cornerPos);
        float faceU = (faceSide < 0.5) ? (bx / max(cornerPos, 0.08))
                                       : ((bx - cornerPos) / max(1.0 - cornerPos, 0.08));
        float inFaceMargin = smoothstep(0.025, 0.08, faceU) * (1.0 - smoothstep(0.92, 0.975, faceU));

        float floorPitch = mix(0.0029, 0.0041, fract(styleRnd * 3.71));
        float nyqY = dEl / floorPitch;
        float aaFloor = 1.0 - smoothstep(0.26, 0.56, nyqY);
        float fy = (elev - baseElev) / floorPitch;
        float floorIdx = floor(fy);
        float winStrip = 0.5 - 0.5 * cos(fy * kStartSkyTau);

        float faceAngW = faceSpan * (2.0 * activeHalfW) * (kStartSkyTau / cellCount);
        float colPitch = mix(0.0022, 0.0032, fract(wRnd * 5.13));
        float cols = clamp(floor(faceAngW / colPitch), 2.0, 10.0);
        float nyqX = (dAz * cols) / max(faceAngW, 1e-4);
        float aaCol = 1.0 - smoothstep(0.24, 0.54, nyqX);
        float ux = faceU * cols;
        float colIdx = floor(ux);
        float colWave = 0.5 - 0.5 * cos(ux * kStartSkyTau);

        // Occasional darker recessed mechanical/sky-lobby floor breaks on tall towers
        float mechCycle = (tierRole <= 1) ? 9.0 : 12.0;
        float isMechFloor = (floorIdx > 3.0 && mod(floorIdx + floor(styleRnd * 6.0), mechCycle) < 0.5) ? 1.0 : 0.0;

        float glassiness = mix(0.35, 1.00, smoothstep(0.16, 0.80, styleRnd));
)GLSL" R"GLSL(
        float horizWeight = mix(0.50, 0.84, glassiness);
        float vertWeight = mix(0.72, 0.44, glassiness);
        // Subtle per-floor luminance variation breaks up uniform procedural bands
        float floorVar = (sbHash(vec2(cell * 4.1 + tierSeed, floorIdx * 2.7)) - 0.5) * 0.28 * aaFloor;
        float bandRaw = (winStrip - 0.5) * 2.0 * aaFloor * horizWeight +
                        (colWave - 0.5) * 2.0 * aaCol * vertWeight + floorVar;
        facadeBand = mix(bandRaw, -0.92 * aaFloor, isMechFloor) * inFaceMargin;

        // Daytime & sunset sky/sun specular glass sheen on curtain-wall window bands
        float paneMask = mix(0.50, winStrip, aaFloor) * mix(0.55, colWave, aaCol) * inFaceMargin;
        float paneVar = 0.58 + 0.84 * sbHash(vec2(cell * 5.3 + colIdx * 1.7 + faceSide * 19.0, floorIdx * 3.1 + tierSeed));
        float sunSpec = pow(clamp(reflSun * 0.5 + 0.5, 0.0, 1.0), 3.6) * fresnel * (0.42 + 0.58 * sunDiscStr);
        float skyRefl = (0.30 + 0.70 * fresnel) * smoothstep(baseElev, baseElev + maxHeight * 0.80, elev);
        glassSheen = glassiness * paneMask * (1.0 - 0.88 * isMechFloor) * (skyRefl * 0.54 + sunSpec * 1.65 * paneVar);

        // Warm glowing office window bands & suites during Sunset and Twilight
        if (cityLights > 0.01 && inFaceMargin > 0.20 && !isClockTower) {
            vec2 wf = fract(vec2(ux, fy));
            // Slightly wider horizontal office ribbon panes with delicate vertical mullions
            float pane = smoothstep(0.12, 0.26, wf.x) * (1.0 - smoothstep(0.74, 0.88, wf.x)) *
                         smoothstep(0.24, 0.40, wf.y) * (1.0 - smoothstep(0.62, 0.78, wf.y));
            float floorActive = sbHash(vec2(cell * 3.7 + tierSeed, floorIdx * 1.9 + 5.1));
            float bandQuiet = step(0.24, sbHash(vec2(cell * 2.3 + tierSeed, floor(floorIdx * 0.35) + 9.7)));
            float suiteCluster = sbHash(vec2(cell * 11.1 + floor(colIdx * 0.5) * 3.1, floorIdx * 7.3 + tierSeed));
            float paneRnd = sbHash(vec2(cell * 17.3 + colIdx * 2.9 + faceSide * 41.0, floorIdx * 11.7 + tierSeed));
            float litScore = (floorActive * 0.48 + suiteCluster * 0.32 + paneRnd * 0.20) * (0.35 + 0.65 * bandQuiet);
            float thresh = mix(0.66, 0.50, smoothstep(0.10, 0.85, cityLights));
            float litPick = smoothstep(thresh, thresh + 0.12, litScore) * (1.0 - isMechFloor);
            float twinkle = 0.86 + 0.14 * sin(t * (1.1 + 1.8 * paneRnd) + cell * 4.3 + floorIdx * 1.9);
            float elevFade = smoothstep(baseElev + 0.004, baseElev + 0.017, elev);
            float aaWin = clamp(aaFloor * (0.40 + 0.60 * aaCol), 0.0, 1.0);
            winLit += pane * litPick * twinkle * elevFade * aaWin * inFaceMargin * cityLights;
            winTemp = sbHash(vec2(cell * 7.1 + floorIdx * 2.3, tierSeed + faceSide * 13.0));
        }
    }

    return SbCityHit(mask, facetLit, cornerEdge, facadeBand, glassSheen,
                     rimWeight, styleRnd, winLit, winTemp, crownGlow * present, beacon);
}
)GLSL" R"GLSL(
// Evaluates a delicate distant harbor suspension bridge flanking a city cluster.
// Returns vec3(silhouetteMask, warmDeckLights, redPylonBeacon).
vec3 sbEvalDistantBridge(float uAngle, float elev, float baseElev, float dAz, float dEl,
                         float centerU, float halfSpan, float cityLights, float t) {
    float du = sbWrapSigned(uAngle, centerU);
    if (abs(du) > halfSpan * 1.15 || elev < baseElev - 0.01 || elev > baseElev + 0.072) {
        return vec3(0.0);
    }

    float px = abs(du) / max(halfSpan, 0.001);
    float aaU = max(dAz / kStartSkyTau * 1.20, 0.00028);
    float aaY = max(dEl * 1.15, 0.00065);

    float deckY = baseElev + 0.023;
    float towerTop = baseElev + 0.056;
    float pylonU = 0.44;
    float distPylon = abs(px - pylonU) * halfSpan;

    // Slim classic H-frame suspension pylons with upper cross-brace
    float pylonHW = max(0.00055, aaU * 0.90);
    float legSep = pylonHW * 2.1;
    float leg1 = 1.0 - smoothstep(pylonHW * 0.45 - aaU * 0.5, pylonHW * 0.45 + aaU * 0.7, abs(distPylon - legSep * 0.5));
    float leg2 = 1.0 - smoothstep(pylonHW * 0.45 - aaU * 0.5, pylonHW * 0.45 + aaU * 0.7, abs(distPylon + legSep * 0.5));
    float braceMask = (1.0 - smoothstep(legSep * 0.55 - aaU * 0.5, legSep * 0.55 + aaU * 0.6, distPylon)) *
                      (exp(-pow((elev - (baseElev + 0.049)) / max(aaY * 1.3, 0.0012), 2.0)) +
                       exp(-pow((elev - (baseElev + 0.037)) / max(aaY * 1.3, 0.0012), 2.0)));
    float pylonY = smoothstep(baseElev - 0.004, baseElev + 0.002, elev) * (1.0 - smoothstep(towerTop - aaY, towerTop + aaY, elev));
    float pylonMask = clamp(max(max(leg1, leg2), braceMask) * pylonY, 0.0, 1.0) * clamp(0.00055 / pylonHW, 0.40, 1.0);

    // Graceful parabolic main suspension cable + subtle horizontal deck ribbon
    float spanFade = 1.0 - smoothstep(0.92, 1.05, px);
    float cableY = deckY + 0.002;
    if (px <= pylonU) {
        float s = px / pylonU;
        cableY = mix(deckY + 0.003, towerTop - 0.001, s * s);
    } else {
        float s = clamp((px - pylonU) / max(1.0 - pylonU, 0.01), 0.0, 1.0);
        cableY = mix(towerTop - 0.001, deckY, 1.0 - (1.0 - s) * (1.0 - s));
    }
    float cableW = max(aaY * 1.15, 0.00095);
    float cableMask = (1.0 - smoothstep(cableW * 0.45, cableW * 1.25, abs(elev - cableY))) * spanFade * 0.78;
    float deckW = max(aaY * 1.35, 0.00125);
    float deckMask = (1.0 - smoothstep(deckW * 0.45, deckW * 1.25, abs(elev - deckY))) * spanFade * 0.85;

    float mask = clamp(max(pylonMask, max(cableMask, deckMask)), 0.0, 1.0);

    // Warm necklace of deck/cable pearls & twin red pylon aviation beacons at twilight
    float warmLights = 0.0;
    float beacon = 0.0;
    if (cityLights > 0.12) {
        float pearlPhase = fract(du * 680.0);
        float pearl = smoothstep(0.28, 0.48, pearlPhase) * (1.0 - smoothstep(0.52, 0.72, pearlPhase));
        float aaPearl = 1.0 - smoothstep(0.28, 0.65, dAz * (680.0 / kStartSkyTau));
        float deckGlow = exp(-abs(elev - (deckY + 0.0008)) / max(aaY * 1.4, 0.0011)) * spanFade;
        float cableGlow = exp(-abs(elev - cableY) / max(aaY * 1.2, 0.00095)) * spanFade * 0.65;
        warmLights = (deckGlow * (0.35 + 0.65 * pearl * aaPearl) + cableGlow * pearl * aaPearl) *
                     smoothstep(0.12, 0.82, cityLights);

        float dTipU = distPylon * kStartSkyTau;
        float dTipY = elev - towerTop;
)GLSL" R"GLSL(
        float dTip = sqrt(dTipU * dTipU + dTipY * dTipY);
        float pulse = 0.55 + 0.45 * sin(t * 2.0 + centerU * 19.0);
        beacon = exp(-dTip * 520.0) * pulse * smoothstep(0.16, 0.74, cityLights);
    }

    return vec3(mask, warmLights, beacon);
}

// Shades a city tier hit with 3D facet shading, subtle facade detail, glass reflections,
// twilight windows, and progressive atmospheric perspective blending into horizonBase.
vec3 sbShadeCityHit(SbCityHit h, vec3 baseTint, vec3 horizonBase, vec3 midSkyCol, vec3 sunCol,
                    float elev, float baseElev, float mistHeight,
                    float hazeAtBase, float hazeAtTop, float detailScale, float winGain,
                    float sunWrap, float nearSunGlow, float hazeStr, float duskSil) {
    // Vertical rising horizon mist + progressive tier aerial perspective (single physical veil, no double attenuation!)
    float vMist = smoothstep(baseElev, baseElev + mistHeight, elev);
    float aerialVeil = mix(hazeAtBase, hazeAtTop, vMist);
    aerialVeil *= mix(1.0, 0.60, duskSil);

    // Subtle per-building architectural material variation (warm limestone/granite vs cool blue-silver glass)
    vec3 matMod = mix(vec3(1.07, 1.01, 0.94), vec3(0.90, 0.99, 1.12), h.matTint);
    vec3 bldgBase = baseTint * matMod;

    // Crisp 3D sunlit vs cool shadowed building facets (distance-scaled before atmospheric mist)
    vec3 shadowFace = mix(bldgBase * 0.58, midSkyCol * 0.30, 0.18 * (1.0 - duskSil));
    vec3 litFace = bldgBase * mix(1.14, 1.38, 1.0 - duskSil) +
                   sunCol * (0.095 + 0.145 * (0.35 + 0.65 * sunWrap)) * (1.0 - 0.64 * duskSil);
    float facetMix = mix(0.50, h.facetLit, mix(0.35, 1.0, detailScale) * mix(1.0, 0.62, duskSil));
    vec3 col = mix(shadowFace, litFace, facetMix);

    // Subtle vertical corner arris catchlight & rooftop/setback cornice rim
    col += sunCol * (h.cornerEdge * (0.060 + 0.080 * h.facetLit) * detailScale * (1.0 - 0.58 * duskSil));
    col += mix(horizonBase, sunCol, 0.62) * (h.rimWeight * (0.075 + 0.145 * sunWrap) * (0.45 + 0.55 * hazeStr) * (1.0 - 0.52 * duskSil));

    // Band-limited horizontal floor/spandrel bands & vertical curtain-wall mullions (visible across ALL times of day!)
    float bandAmt = (0.255 * detailScale) * mix(1.0, 0.42, duskSil);
    col *= clamp(1.0 + h.facadeBand * bandAmt, 0.55, 1.45);

    // Daytime & sunset reflective glass sky/sun specular sheen on curtain-wall window strips
    vec3 skyGlassCol = mix(mix(midSkyCol, horizonBase, 0.48) * 1.24, sunCol * 1.02, 0.28 + 0.50 * sunWrap);
    float glassMix = clamp(h.glassSheen * 0.46 * detailScale * (1.0 - 0.78 * duskSil), 0.0, 0.56);
    col = mix(col, skyGlassCol, glassMix);
    col += sunCol * (h.glassSheen * (0.35 + 0.65 * h.facetLit) * 0.22 * detailScale * (1.0 - 0.80 * duskSil));

    // Single physical atmospheric aerial perspective veil (progressively mists Far -> Mid -> Near + base valley mist)
    col = mix(col, horizonBase, clamp(aerialVeil, 0.0, 0.90));
    col += sunCol * (nearSunGlow * 0.085 + sunWrap * 0.040) * (0.35 + 0.55 * hazeStr) * (1.0 - 0.55 * duskSil);

    // Warm twilight/sunset office windows (amber, warm white, rare cool modern office) + crown uplighting + ruby beacons
    vec3 winAmber = vec3(1.52, 0.86, 0.30);
    vec3 winWarmWhite = vec3(1.52, 1.30, 0.86);
    vec3 winCoolOffice = vec3(0.96, 1.20, 1.46);
)GLSL" R"GLSL(
    vec3 winCol = (h.winTemp > 0.86) ? winCoolOffice : mix(winAmber, winWarmWhite, clamp(h.winTemp / 0.86, 0.0, 1.0));
    float winAtten = mix(0.50, 1.0, 1.0 - aerialVeil * 0.70);
    col += winCol * (h.winLit * winGain * winAtten);
    col += vec3(1.42, 1.04, 0.58) * (h.crownGlow * winGain * 0.50 * winAtten);
    col += vec3(2.20, 0.22, 0.14) * h.beacon;

    return col;
}

vec3 sbAces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 sbToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(max(c, 0.0), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
)GLSL" R"GLSL(
void main() {
    vec3 rayDir = normalize(u_camFwd
                            + v_ndc.x * (u_tanHalfFov * u_aspect) * u_camRight
                            + v_ndc.y * u_tanHalfFov * u_camUp);

    // Fixed world-space horizon offset (independent of camera pitch u_camFwd.y) so the distant
    // city skyline, treeline, sun, and clouds stay 100% locked to the 3D world when the camera tilts.
    const float horY = -0.128;
    vec3 skyRay = normalize(vec3(rayDir.x, rayDir.y - horY, rayDir.z));
    float elev = skyRay.y;
    float skyH = clamp(elev * 3.05, 0.0, 1.0);

    vec2 rayHz = skyRay.xz;
    float rayHzLen = max(length(rayHz), 1e-4);
    vec2 rayHzN = rayHz / rayHzLen;

    // Seam-free analytic angular footprint across the full 360-degree sphere (zero atan branch seam!)
    vec3 dSkyDx = dFdx(skyRay);
    vec3 dSkyDy = dFdy(skyRay);
    float dAz = clamp((length(dSkyDx.xz) + length(dSkyDy.xz)) / rayHzLen, 0.0004, 0.025);
    float dEl = clamp(abs(dSkyDx.y) + abs(dSkyDy.y), 0.0004, 0.025);
    float az = atan(skyRay.z, skyRay.x);
    float uAngle = fract(az / kStartSkyTau + 1.0);

    vec3 sunDir = normalize(u_sunDir);
    float sunCos = clamp(dot(skyRay, sunDir), -1.0, 1.0);
    vec2 sunHz = sunDir.xz;
    float sunHzLen = max(length(sunHz), 1e-4);
    vec2 sunHzN = sunHz / sunHzLen;
    float sunAz = clamp(dot(rayHzN, sunHzN), -1.0, 1.0);

    float sunDiscStr = u_atmosphere.x;
    float cityLights = u_atmosphere.y;
    float starVis = u_atmosphere.z;
    float hazeStr = u_atmosphere.w;

    // 1. Mood-synchronized Rayleigh atmospheric sky dome (rich upper sky -> luminous horizon)
    vec3 horizonBase = mix(u_horizonCool, u_horizonWarm, pow(0.5 + 0.5 * sunAz, 2.2) * 0.76);
    float rayT = pow(skyH, 0.58);
    vec3 skyCol = mix(horizonBase, u_midSkyColor, smoothstep(0.0, 0.36, rayT));
    skyCol = mix(skyCol, u_zenithColor, smoothstep(0.24, 0.84, rayT));
    float airmass = exp(-max(elev, 0.0) * 14.5);
    skyCol = mix(skyCol, mix(horizonBase, u_horizonWarm, 0.42), airmass * (0.36 + 0.22 * hazeStr));

    // 2. Upper-sky twinkling stars during Twilight Dusk / early Dawn
    if (starVis > 0.005 && elev > 0.075) {
        float elevMask = smoothstep(0.095, 0.23, elev) * (1.0 - 0.50 * pow(max(sunCos, 0.0), 4.0));
        vec2 stUv1 = vec2(uAngle * 144.0, elev * 64.0);
        vec2 stCell1 = vec2(mod(floor(stUv1.x), 144.0), floor(stUv1.y));
        vec2 stLoc1 = fract(stUv1) - 0.5;
        float r1 = sbHash(stCell1 + vec2(17.1, 43.7));
        if (r1 > 0.910) {
            vec2 jit = (vec2(sbHash(stCell1 + vec2(3.7, 9.1)), sbHash(stCell1 + vec2(19.3, 5.4))) - 0.5) * 0.64;
            float sd = length(stLoc1 - jit);
            float core = 1.0 - smoothstep(0.03, 0.13, sd);
            float tw = 0.72 + 0.28 * sin(u_time * (1.8 + 3.2 * fract(r1 * 23.0)) + r1 * 90.0);
            vec3 stTint = mix(vec3(0.84, 0.92, 1.15), vec3(1.15, 0.96, 0.84), fract(r1 * 41.0));
            skyCol += stTint * (core * tw * elevMask * starVis * 1.15);
        }
        vec2 stUv2 = vec2(uAngle * 240.0, elev * 108.0);
        vec2 stCell2 = vec2(mod(floor(stUv2.x), 240.0), floor(stUv2.y));
        vec2 stLoc2 = fract(stUv2) - 0.5;
        float r2 = sbHash(stCell2 + vec2(71.3, 29.9));
        if (r2 > 0.930) {
            vec2 jit2 = (vec2(sbHash(stCell2 + vec2(11.1, 2.3)), sbHash(stCell2 + vec2(7.7, 15.9))) - 0.5) * 0.62;
            float sd2 = length(stLoc2 - jit2);
)GLSL" R"GLSL(
            float core2 = 1.0 - smoothstep(0.025, 0.11, sd2);
            float tw2 = 0.76 + 0.24 * sin(u_time * (2.4 + 2.5 * fract(r2 * 17.0)) + r2 * 64.0);
            skyCol += vec3(0.92, 0.94, 1.08) * (core2 * tw2 * elevMask * starVis * 0.65);
        }
    }

    // 3. Multi-zone Henyey-Greenstein Mie aureole, tight corona, crepuscular rays, and limb-darkened photosphere disc
    float dSun = sqrt(max(2.0 * (1.0 - sunCos), 0.0));
    float aboveHor = smoothstep(-0.06, 0.05, elev);
    float g1 = 0.74;
    float mieBroad = (1.0 - g1 * g1) / pow(max(1.0 + g1 * g1 - 2.0 * g1 * sunCos, 0.12), 1.5);
    float g2 = 0.93;
    float mieMed = (1.0 - g2 * g2) / pow(max(1.0 + g2 * g2 - 2.0 * g2 * sunCos, 0.03), 1.5);
    float tightCorona = exp(-dSun * 22.0) * (0.20 + 0.80 * sunDiscStr);
    float softHalo = exp(-dSun * 10.5) * (0.28 + 0.42 * sunDiscStr);

    skyCol += u_sunColor * (mieBroad * 0.011 + mieMed * 0.008 + softHalo * 0.22 + tightCorona * 0.68) * aboveHor;

    // Subtle radial crepuscular shafts fanning gently around the sun
    if (hazeStr > 0.05 && dSun < 0.72) {
        vec3 sunRight = normalize(vec3(-sunDir.z, 0.0, sunDir.x));
        vec3 sunUp = cross(sunRight, sunDir);
        vec2 sunOff = vec2(dot(skyRay, sunRight), dot(skyRay, sunUp));
        float rAng = atan(sunOff.y, sunOff.x);
        float shafts = 0.50 + 0.36 * sin(rAng * 11.0 + 0.5) * cos(rAng * 5.0 - 1.1)
                     + 0.18 * sin(rAng * 17.0 + u_time * 0.06);
        float rayEnv = smoothstep(0.46, 0.98, shafts) * exp(-dSun * 4.5) *
                       smoothstep(0.024, 0.11, dSun) * aboveHor;
        skyCol += u_sunColor * (rayEnv * 0.22 * hazeStr * (0.30 + 0.70 * sunDiscStr));
    }

    // Limb-darkened photosphere disc (composited with cloud occlusion below)
    vec3 sunDiscCol = vec3(0.0);
    if (sunDiscStr > 0.01 && dSun < 0.06) {
        float uDisc = clamp(dSun / 0.030, 0.0, 1.0);
        float limb = pow(max(1.0 - uDisc * uDisc, 0.0), 0.36);
        float discMask = (1.0 - smoothstep(0.0255, 0.0335, dSun)) * sunDiscStr * smoothstep(-0.015, 0.035, elev);
        vec3 photoTint = mix(vec3(1.00, 0.85, 0.60), vec3(1.14, 1.10, 1.04), limb);
        sunDiscCol = u_sunColor * photoTint * (3.10 * discMask);
    }

    // 4. Three dome-projected cloud layers (high wispy cirrus, billowing mid cumulus, low horizon bank)
    float cloudOcc = 0.0;
    vec3 cloudAccumCol = vec3(0.0);
    float cloudAccumAlpha = 0.0;
    if (elev > 0.004) {
        vec2 domeUv = skyRay.xz / (elev + 0.145);

        // 4a. High fast-drifting anisotropic cirrus wisps streaking across upper open sky
        mat2 cirRot = mat2(0.82, 0.57, -0.57, 0.82);
        vec2 pCir = cirRot * domeUv * vec2(0.82, 2.55) + vec2(u_time * 0.042, u_time * 0.014) + vec2(4.7, 9.2);
        float cirWarp = sbNoise(pCir * 0.85 + vec2(2.3, 6.1)) - 0.5;
        float cirRaw = sbNoise(pCir + vec2(cirWarp * 0.90, -cirWarp * 0.50)) * 0.65 +
                       sbNoise(pCir * 2.25 + vec2(cirWarp * 0.4, cirWarp * 0.4)) * 0.35;
        float cirCov = smoothstep(0.60, 0.85, cirRaw);
        float cirA = cirCov * smoothstep(0.09, 0.27, elev) * 0.44;
        vec3 cirCol = mix(u_cloudLit * 0.98, u_cloudRim, pow(max(sunCos, 0.0), 2.5) * 0.55);
        skyCol = mix(skyCol, cirCol, cirA);
        cloudOcc = max(cloudOcc, cirA * 0.30);

        // 4b. Low slow distant horizon cloud bank catching warm horizon glow
)GLSL" R"GLSL(
        vec2 pLow = domeUv * vec2(1.35, 0.72) + vec2(u_time * 0.016, -u_time * 0.006) + vec2(15.2, -6.4);
        float lowRaw = sbNoise(pLow) * 0.62 + sbNoise(pLow * 2.10 + vec2(4.1, 7.9)) * 0.38;
        float lowBand = smoothstep(0.024, 0.075, elev) * (1.0 - smoothstep(0.13, 0.24, elev));
        float lowA = smoothstep(0.56, 0.82, lowRaw) * lowBand * 0.34;
        if (lowA > 0.005) {
            float lowSun = pow(0.5 + 0.5 * sunAz, 2.5);
            vec3 lowCol = mix(mix(u_cloudShadow, horizonBase, 0.32),
                              mix(u_cloudLit, u_horizonWarm, 0.36),
                              0.28 + 0.72 * lowSun);
            skyCol = mix(skyCol, lowCol, lowA);
            cloudOcc = clamp(cloudOcc + lowA * 0.40, 0.0, 1.0);
        }

        // 4c. Sculpted billowing mid-altitude cumulus formations with directional sun self-shadowing & silver lining
        vec2 pMid = domeUv * 1.18 + vec2(u_time * 0.028, u_time * 0.013) + vec2(2.6, 5.1);
        float warp = sbNoise(pMid * 0.95 + vec2(4.1, 2.7)) - 0.5;
        vec2 qMid = pMid + vec2(warp * 0.72, -warp * 0.52);
        float cBase = sbFbmCloud(qMid, u_quality);
        float cov = smoothstep(0.52, 0.80, cBase);
        float horFade = smoothstep(0.028, 0.145, elev);
        float midA = cov * horFade * 0.92;

        if (midA > 0.005) {
            float cSun1 = sbFbmCloud(qMid + sunHzN * 0.22, u_quality);
            float shadowDiff = (cBase - cSun1);
            if (u_quality >= 2) {
                float cSun2 = sbFbmCloud(qMid + sunHzN * 0.44, 1);
                shadowDiff = shadowDiff * 0.62 + (cBase - cSun2) * 0.38;
            }
            float litTop = clamp(0.44 + shadowDiff * 2.8 + smoothstep(0.58, 0.86, cBase) * 0.34, 0.0, 1.0);
            float forwardScatter = pow(max(sunCos, 0.0), 6.0) * smoothstep(0.05, 0.45, cov) * (1.0 - cov * 0.56);
            float sunWarmth = pow(max(sunCos, 0.0), 2.6) * 0.32;
            vec3 cShadow = mix(u_cloudShadow, horizonBase * 0.48, 0.14);
            vec3 cLit = u_cloudLit + u_cloudRim * sunWarmth;
            vec3 cCol = mix(cShadow, cLit, litTop) + u_cloudRim * (forwardScatter * 1.05);
            cCol = mix(horizonBase, cCol, smoothstep(0.025, 0.15, elev));
            cloudAccumCol = cCol;
            cloudAccumAlpha = midA;
            cloudOcc = clamp(cloudOcc + midA * 0.88, 0.0, 0.92);
        }
    }

    // Composite occluded photosphere disc behind mid cumulus, then paint illuminated cumulus & silver rims over it
    skyCol += sunDiscCol * (1.0 - cloudOcc);
    if (cloudAccumAlpha > 0.005) {
        skyCol = mix(skyCol, cloudAccumCol, cloudAccumAlpha);
    }

    // 5. 360-degree seamless 3-tier macro-clustered distant cityscape with preserved atmospheric perspective
)GLSL" R"GLSL(
    vec3 openSky = skyCol;
    float baseElev = 0.022;
    if (elev > -0.02 && elev < 0.24) {
        float sunWrap = pow(0.5 + 0.5 * sunAz, 4.0);
        float nearSunGlow = exp(-dSun * 5.0);
        float duskSil = smoothstep(0.30, 0.95, cityLights);

        // Tier 0 (Far): towering misty downtown core (strongest aerial haze, soft 3D facets, opaque occlusion)
        SbCityHit farCity = sbEvalCityTier(uAngle, elev, baseElev, dAz, dEl,
                                           148.0, 0.130, 11.0, 0,
                                           rayHzN, sunHzN, sunDiscStr, cityLights * 0.72, u_time);
        if (farCity.mask > 0.004 || farCity.beacon > 0.004) {
            vec3 farCol = sbShadeCityHit(farCity, u_cityFarColor, horizonBase, u_midSkyColor, u_sunColor,
                                         elev, baseElev, 0.100, 0.68, 0.38, 0.56, 0.82,
                                         sunWrap, nearSunGlow, hazeStr, duskSil);
            skyCol = mix(skyCol, farCol, farCity.mask);
            skyCol += vec3(2.05, 0.20, 0.13) * farCity.beacon * (1.0 - farCity.mask);
        }

        // Subtle distant harbor suspension bridges on natural waterfront flanks (visible along cluster skirts)
        vec3 br0 = sbEvalDistantBridge(uAngle, elev, baseElev - 0.002, dAz, dEl, 0.495, 0.0165, cityLights, u_time);
        vec3 br1 = sbEvalDistantBridge(uAngle, elev, baseElev - 0.002, dAz, dEl, 0.258, 0.0155, cityLights, u_time);
        vec3 br2 = sbEvalDistantBridge(uAngle, elev, baseElev - 0.002, dAz, dEl, 0.842, 0.0150, cityLights, u_time);
        vec3 bridge = max(br0, max(br1, br2));
        if (bridge.x > 0.004 || bridge.y > 0.004 || bridge.z > 0.004) {
            float brMist = smoothstep(baseElev, baseElev + 0.062, elev);
            vec3 brBase = mix(u_cityFarColor, u_cityNearColor, 0.35);
            vec3 brCol = mix(brBase, horizonBase, mix(0.62, 0.34, brMist) * mix(1.0, 0.68, duskSil));
            brCol += u_sunColor * (sunWrap * 0.08 + nearSunGlow * 0.09) * (1.0 - 0.55 * duskSil);
            skyCol = mix(skyCol, brCol, bridge.x);
            skyCol += vec3(1.50, 1.02, 0.45) * (bridge.y * 0.72);
            skyCol += vec3(2.05, 0.20, 0.13) * bridge.z;
        }

        // Tier 1 (Mid): primary architectural skyscrapers (moderate haze, crisp 3D facets & glass bands, opaque occlusion)
        float uMid = fract(uAngle + 0.0041);
        SbCityHit midCity = sbEvalCityTier(uMid, elev, baseElev - 0.002, dAz, dEl,
                                           128.0, 0.095, 47.0, 1,
                                           rayHzN, sunHzN, sunDiscStr, cityLights * 0.92, u_time);
        if (midCity.mask > 0.004 || midCity.beacon > 0.004) {
            vec3 midTint = mix(u_cityFarColor, u_cityNearColor, 0.58);
            vec3 midCol = sbShadeCityHit(midCity, midTint, horizonBase, u_midSkyColor, u_sunColor,
                                         elev, baseElev - 0.002, 0.076, 0.50, 0.22, 0.88, 1.18,
                                         sunWrap, nearSunGlow, hazeStr, duskSil);
            skyCol = mix(skyCol, midCol, midCity.mask);
            skyCol += vec3(2.20, 0.22, 0.14) * midCity.beacon * (1.0 - midCity.mask);
        }

        // Tier 2 (Near): parkside/waterfront mid-rise & rooftop tier tucked behind treeline (richest contrast, softly misted)
        float uNear = fract(uAngle + 0.0093);
        SbCityHit nearCity = sbEvalCityTier(uNear, elev, baseElev - 0.005, dAz, dEl,
)GLSL" R"GLSL(
                                            104.0, 0.055, 89.0, 2,
                                            rayHzN, sunHzN, sunDiscStr, cityLights, u_time);
        if (nearCity.mask > 0.004) {
            vec3 nearTint = u_cityNearColor * 0.90;
            vec3 nearCol = sbShadeCityHit(nearCity, nearTint, horizonBase, u_midSkyColor, u_sunColor,
                                          elev, baseElev - 0.005, 0.048, 0.36, 0.14, 1.00, 1.32,
                                          sunWrap, nearSunGlow, hazeStr, duskSil);
            skyCol = mix(skyCol, nearCol, nearCity.mask);
        }

        // Gentle atmospheric valley mist pooling right behind the rolling park treeline
        float parkMist = exp(-max(elev - (baseElev - 0.004), 0.0) * 48.0) * smoothstep(-0.015, 0.014, elev);
        vec3 mistCol = mix(horizonBase, u_horizonWarm, 0.26 * (0.5 + 0.5 * sunAz));
        skyCol = mix(skyCol, mistCol, parkMist * mix(0.28, 0.16, duskSil));
    }

    // 6. Rolling distant park treeline ridge tucking the city base naturally into the miniature-park horizon
    float canopyDetail = (0.0020 * sin(az * 29.0 + 0.4) + 0.0011 * cos(az * 53.0 - 1.2))
                       * (1.0 - smoothstep(0.003, 0.012, dAz));
    float ridge = 0.032 + 0.0085 * sin(az * 3.0 + 0.7) + 0.0055 * sin(az * 7.0 - 1.4)
                + 0.0028 * cos(az * 13.0 + 2.1) + canopyDetail;
    if (u_hyperrealism != 0) {
        // Leave the skyline just visible through two overlapping sunlit ridges.
        skyCol = mix(openSky, skyCol, 0.24);
        float farRidge = 0.072+0.014*sin(az*6.0)+0.008*cos(az*11.0)+canopyDetail;
        vec3 distant = mix(u_hillColor,horizonBase,0.60);
        skyCol = mix(skyCol,distant,0.85*(1.0-smoothstep(farRidge-0.006,farRidge+0.006,elev)));
        ridge += 0.019+0.008*sin(az*9.0);
    }
    float ridgeMask = 1.0 - smoothstep(ridge - max(dEl * 2.2, 0.004), ridge + max(dEl * 2.2, 0.004), elev);
    if (ridgeMask > 0.002) {
        vec3 hillCol = mix(u_hillColor, horizonBase, 0.30);
        hillCol *= 0.90 + 0.18 * (0.5 + 0.5 * sunAz);
        skyCol = mix(skyCol, hillCol, ridgeMask * 0.95);
    }

    // 7. ACES filmic tone map + sRGB conversion + seamless sRGB convergence into synchronized terrain fog below horizon
    vec3 outCol = u_hyperrealism != 0 ? skyCol * 1.02 : sbToSrgb(sbAces(skyCol * 1.02));
    float seamBlend = smoothstep(0.026, -0.028, elev);
    outCol = mix(outCol, u_skyHorizon, seamBlend * 0.96);
    fragColor = vec4(outCol, 1.0);
}
)GLSL";

// Seamless decorative sunlit grassy backyard perimeter apron surrounding [0..u_mapSize] on all 4 sides.
// Gameplay and the HDR start flyover use a shared grid at each corner. Other views retain a feathered apron.
constexpr const char* kMeadowApronVs = R"GLSL(
uniform mat4 u_viewProj;
uniform vec2 u_mapSize;
uniform float u_apronSpan;
uniform float u_groundLift;
uniform float u_horizon;
uniform int u_vista;
uniform float u_first;
uniform float u_time;
out vec3 v_worldPos;
out vec3 v_tint;

float randYard(float id) {
    float a = fract(id * 0.1031);
    a *= a + 33.33;
    return fract(a * (a + a));
}

vec2 radial(float a) { return vec2(cos(a),sin(a)); }

float lawn(vec2 p) {
    vec2 d = max(-p,p-u_mapSize);
    float r = length(max(d,vec2(0)));
    float swell = sin(p.x*0.67+p.y*0.31) * sin(p.y*0.84-p.x*0.23);
    float mound = sin(p.x*1.31+1.7*sin(p.y*0.53))*sin(p.y*1.07-1.3*sin(p.x*0.61));
    float relief = -0.002 + smoothstep(0.4,4.5,r)*(0.24 + 0.32*swell)
                  + smoothstep(2.5,9.0,r)*0.30*mound
                  + smoothstep(4.5,18.0,r)*(0.7+0.66*sin(p.x*0.28+p.y*0.23));
    return mix(relief,0.94,smoothstep(16.0,20.0,r));
}

// Slow noise along the boundary. Shared by the earthen crest and the hedge/rock gating.
float edgeWobble(float s) {
    return 0.5+0.5*sin(s*0.83+1.9*sin(s*0.37+2.0))*sin(s*0.29+0.7);
}

// Smooth 16-face, two-tier lump. Used for mounds, boulders and hedge crowns.
vec3 lump(int tri0, int tri, vec2 uv, float variation, float size, float squash, float b) {
    int face = ((tri-tri0)/2)%16;
    float tier = float(face/8)+uv.y;
    face %= 8;
    vec2 dir = radial((float(face)+uv.x)*0.785398+variation);
    vec2 off = dir*size*(tier<1.0 ? 0.94 : (tier<2.0 ? 0.76 : 0.0));
    off *= vec2(1.0,0.72+0.26*b)*(0.91+0.15*sin(dir.x*17.0+variation));
    return vec3(off,mix(-0.09,size*squash,tier==1.0 ? 0.73 : tier*0.5));
}

vec2 onSide(int side, float s, float r) {
    if (side == 0) return vec2(s,-r);
    if (side == 1) return vec2(s,u_mapSize.y+r);
    if (side == 2) return vec2(-r,s);
    return vec2(u_mapSize.x+r,s);
}

)GLSL" R"GLSL(
// Match the corner grid to every strip vertex. Stretch only beyond the hedges.
float yardKnot(float row) {
    if (row<=1.0) return 0.095*row;
    if (row==2.0) return 0.25;
    if (row==3.0) return 0.39;
    if (row<=15.0) return (row-3.0)*0.5;
    float reach = min(20.0,u_apronSpan);
    if (row<=29.0) return mix(6.0,reach,(row-15.0)/14.0);
    return mix(reach,u_apronSpan,(row-29.0)/3.0);
}

void main() {
    int id = gl_VertexID;
    int q = id/6;
    int c = id%6;
    vec2 uv = vec2((c==1 || c==2 || c==5)?1.0:0.0, (c==1 || c>=4)?1.0:0.0);
    v_tint = vec3(1.0);
    vec2 p;
    float y;
    if (u_vista <= 1) {
        int side = u_vista == 0 ? q : gl_InstanceID;
        float len = side<2 ? u_mapSize.x : u_mapSize.y;
        float r = uv.y*u_apronSpan;
        if (u_vista == 0) {
            p = onSide(side,mix(-r,len+r,uv.x),r);
        } else {
            // Each instance owns a 96-column strip and one 32-column quadrant.
            int col = q%128;
            r = yardKnot(float(q/128)+uv.y);
            if (col<96) {
                p = onSide(side,len*((float(col)+uv.x)/96.0),r);
            } else {
                float x = yardKnot(float(col-96)+uv.x);
                p = onSide(side%2,side<2 ? -x : u_mapSize.x+x,r);
                r = length(vec2(x,r));
            }
        }
        y = u_vista==0 ? -0.002 : lawn(p);
        if (u_vista==1 && r<0.95) {
            float crest = 0.16+0.11*sin(dot(p,vec2(4.1,3.3)))+0.055*sin(dot(p,vec2(9,11)));
            float wob = edgeWobble(dot(clamp(p,vec2(0),u_mapSize),vec2(1)));
            crest *= 0.35+1.5*wob;
            y += crest*smoothstep(0.01,0.26,r)*(1.0-smoothstep(0.26,0.87+0.9*wob,r));
        }
    } else {
        // Each instance owns a one-tile section. Stable seeds keep the plants rooted during pans.
        int side = u_vista-2;
        float s = u_first + float(gl_InstanceID);
        float seed = s+float(side)*713.0+171.0;
        float len = side<2 ? u_mapSize.x : u_mapSize.y;
        int tri = id/3;
        int k = id%3;
        // Outside the mid yard only the two hedge lobes can reach the arc.
        float section = max(-s,s+1.0-len);
        if ((section>12.0 && (tri<388 || tri>=452)) ||
            (section>5.0 && (tri<148 || (tri>=244 && tri<276))) ||
            (section>9.0 && tri<244)) {
            gl_Position = vec4(2,2,2,1);
            return;
        }
        float h = 0.0;
        vec2 offset = vec2(0.0);
        float along = s+0.5;
        float r = 0.0;
)GLSL" R"GLSL(
        if (tri >= 244) {
            // Deep backyard: crest mounds, mid-yard rocks and flowers, hedgerow crowns, twigs and leaves.
            int n = tri-244;
            float a = randYard(seed+float(n/32)*41.0+19.7);
            float b = randYard(seed+float(n/32)*17.0+3.9);
            if (n < 32) {
                // One clumped dirt mound just outside the crest.
                float variation = seed+500.0;
                vec3 l = lump(244,tri,uv,variation,0.30+0.55*a,0.34,b);
                along += (b-0.5)*0.7;
                r = 0.25+0.95*a*b;
                offset = l.xy*vec2(1.0,0.8);
                h = l.z;
                v_tint = mix(vec3(0.16,0.10,0.06),vec3(0.07,0.047,0.03),a)*(0.45+0.5*uv.y+0.25*l.x);
            } else if (n < 96) {
                // Two weathered fieldstones, gated per tile so they stay scattered.
                int lobe = (n-32)/32;
                float variation = seed+620.0+float(lobe)*31.0;
                float g = randYard(variation+3.3);
                if (g < 0.42) { gl_Position = vec4(2,2,2,1); return; }
                vec3 l = lump(244+32+lobe*32,tri,uv,variation,0.38+0.80*a*a,0.62+0.3*b,b);
                along += (b-0.5)*0.9;
                r = 2.6+7.4*b;
                offset = l.xy;
                h = l.z;
                v_tint = mix(vec3(0.24,0.21,0.17),vec3(0.13,0.145,0.10),a)*max(0.12,0.28+0.5*uv.y+0.4*l.x/(0.4+a));
)GLSL" R"GLSL(
            } else if (n < 144) {
                // Clover tufts with wildflower crowns across the mid yard.
                int m = n-96;
                float plant = seed*13.0+311.0+float(m/6);
                float pa = randYard(plant);
                float pb = randYard(plant+23.6);
                float blade = float(m%6);
                along = s+randYard(plant+1.17);
                r = 2.4+8.0*pb;
                float size = 0.30+0.55*randYard(plant+5.3);
                vec2 dir = radial(blade*1.0472+6.28*pa);
                float tip = k==2 ? 1.0 : 0.0;
                if (pa>0.55 && m%6!=5) {
                    // Petals of a clover/wildflower head: white, yellow or lilac.
                    h = size*(0.62+0.07*tip);
                    offset = (dir*0.15+vec2(-dir.y,dir.x)*(float(k)-0.5)*0.15)*size*(1.0-tip);
                    vec3 petal = pb<0.4 ? vec3(0.92,0.9,0.82) : (pb<0.75 ? vec3(0.95,0.72,0.1) : vec3(0.55,0.4,0.75));
                    v_tint = mix(petal,petal*0.7,tip);
                } else {
                    float lean = randYard(plant+blade*7.7);
                    h = mix(-0.06,size*(0.8-0.4*lean),tip);
                    offset = dir*size*(0.06+tip*(0.12+0.25*lean))+vec2(-dir.y,dir.x)*(float(k)-0.5)*0.08*(1.0-tip);
                    offset.x += tip*0.04*sin(u_time*1.4+s+r);
                    v_tint = mix(vec3(0.012,0.04,0.008),vec3(0.07+0.1*pb,0.26+0.12*pa,0.05),tip);
                }
            } else if (n < 208) {
                // Layered hedgerow crowns, two ranks deep, darkening with distance.
                int lobe = (n-144)/32;
                float variation = seed+910.0+float(lobe)*37.0;
                // Hedge lobes start at tri 144, so n/32 would split a lobe. Seed per lobe instead.
                a = randYard(variation+19.7);
                b = randYard(variation+3.9);
                vec3 l = lump(244+144+lobe*32,tri,uv,variation,lobe==0 ? 0.85+0.75*a : 1.25+0.9*a,0.8+0.2*b,b);
                along += (a-0.5)*1.5;
                r = lobe==0 ? 10.5+3.2*b : 15.0+7.0*b;
                offset = l.xy;
                h = l.z+(lobe==0 ? 0.05 : 0.3)+0.12*sin(variation+l.x*9.0+l.y*5.0);
                v_tint = mix(vec3(0.006,0.03,0.018),vec3(0.032,0.075,0.022),b)*max(0.08,0.42+0.18*uv.y+0.3*l.x)*(lobe==0 ? 1.0 : 0.75);
            } else if (n < 232) {
                // Fallen twigs and bark strips lying flat on the soil.
                int tq = (n-208)/2;
                float ts = seed*3.0+float(tq)*13.7+777.0;
                float ta = randYard(ts);
                float tb = randYard(ts+4.4);
                vec2 dir = radial(6.283*ta);
                float len = 0.30+0.75*tb;
                along = s+randYard(ts+1.3);
                r = 0.15+9.0*tb*tb*tb;
                offset = dir*(uv.x-0.5)*len+vec2(-dir.y,dir.x)*(uv.y-0.5)*(0.035+0.03*ta);
                h = 0.03+0.05*uv.x*tb;
                v_tint = mix(vec3(0.20,0.15,0.09),vec3(0.07,0.04,0.02),ta)*(0.7+0.5*uv.x);
            } else {
                // Dried leaves: flat diamonds in russet and ochre.
                int lq = (n-232)/2;
                float ls = seed*5.0+float(lq)*9.1+991.0;
                float la = randYard(ls);
                float lb = randYard(ls+6.6);
                vec2 dir = radial(6.283*la);
                float len = 0.045+0.06*lb;
                along = s+randYard(ls+2.2);
                r = 0.1+8.5*lb*lb;
                offset = dir*(uv.x-0.5)*len*2.0+vec2(-dir.y,dir.x)*(uv.y-0.5)*len;
                h = 0.025+0.03*uv.y;
                v_tint = mix(vec3(0.26,0.13,0.035),vec3(0.13,0.07,0.025),la)*(0.75+0.5*lb);
            }
)GLSL" R"GLSL(
        } else if (tri < 96) {
            // Sixteen tufts of six tapered blades. Occasional crowns of pale petals.
            float plant = seed*17.0+float(tri/6);
            float a = randYard(plant);
            float b = randYard(plant+23.6);
            float blade = float(tri%6);
            along = s+randYard(plant+1.17);
            r = 0.43+3.61*b*b;
            float size = 0.35+0.76*randYard(plant+5.3);
            vec2 dir = radial(blade*(a>0.91 ? 1.25664 : 1.0472)+6.28*a);
            vec2 across = vec2(-dir.y,dir.x);
            float tip = k==2 ? 1.0 : 0.0;
            if (a>0.91 && tri%6!=5) {
                h = size*(0.77+0.07*tip);
                offset = (dir*0.17 + across*(float(k)-0.5)*0.17)*size*(1.0-tip);
                v_tint = mix(b>0.5 ? vec3(1.0,0.93,0.71) : vec3(1.0,0.51,0.035),
                             vec3(0.87,0.26,0.01),tip);
            } else {
                float lean = randYard(plant+blade*7.7);
                h = mix(-0.06,size*(0.92-0.48*lean),tip);
                offset = dir*size*(0.06+tip*(0.13+0.29*lean))
                       + across*(float(k)-0.5)*0.092*(1.0-tip);
                offset.x += tip*0.046*sin(u_time*1.6+s+r);
                if (a>0.91) {
                    h = mix(-0.06,size*0.88,tip);
                    offset = vec2((float(k)-0.5)*0.035*(1.0-tip),0.0);
                }
                v_tint = mix(vec3(0.017,0.043,0.006),vec3(0.16+0.22*b,0.39+0.19*a,0.039),tip);
            }
        } else if (tri < 128 || tri >= 148) {
            // Faceted mossy stones and layered, irregular leafy crowns beyond the bank.
            bool bush = tri>=148;
            int lobe = bush ? (tri-148)/32 : 0;
            float variation = seed+float(lobe)*29.8;
            float a = randYard(variation+11.4);
            float b = randYard(variation+0.8);
            r = bush ? 5.84+1.7*b : 0.49+0.78*b*b;
            float size = bush ? 0.93+1.23*a : 0.07+0.45*a;
            if (lobe>0) {
                along += (a-0.5)*1.52;
                r = 5.40+1.12*b;
                size = 0.43+0.64*a;
            }
            int face = ((tri-(bush?148:96))/2)%16;
            float tier = float(face/8)+uv.y;
            if (!bush) along += (b-0.5)*0.56;
            face %= 8;
            vec2 dir = radial((float(face)+uv.x)*0.785398+variation);
            offset = dir*size*(tier<1.0 ? 0.94 : (tier<2.0 ? 0.76 : 0.0));
            offset *= vec2(1.0,0.72+0.26*b)*(0.91+0.15*sin(dir.x*17.0+variation));
            h = mix(-0.09,size*(bush?1.48:0.68),tier==1.0 ? 0.73 : tier*0.5);
            if (bush) {
                h += (tier==1.0 ? 0.18*sin(variation+dir.y*19.0) : 0.0);
                if (lobe>0) h += 0.35+0.49*b;
            }
            vec3 base = bush ? mix(vec3(0.015,0.080,0.039),vec3(0.095,0.21,0.024),b)
                             : mix(vec3(0.20,0.15,0.11),vec3(0.12,0.15,0.069),a);
            v_tint = base*max(0.10,0.22+tier*0.69+0.34*dir.x+0.14*dir.y);
)GLSL" R"GLSL(
        } else {
            // Five arched root segments, two sloping faces each. Sink the ends in soil.
            float a = randYard(seed+3.1);
            float t = (float((tri-128)/4)+uv.x)*0.2;
            float crossRoot = float(((tri-128)/2)%2)+uv.y-1.0;
            float arch = sin(t*3.141593)*smoothstep(0.12,0.44,randYard(seed+7.1));
            along += (t-0.5)*(0.72+0.81*a);
            r = 0.35+0.49*a+0.15*sin(8.0*t+seed)+crossRoot*(0.12-0.067*t);
            h = -0.045+arch*(0.23+0.065*a-0.095*abs(crossRoot));
            v_tint = mix(vec3(0.19,0.092,0.038),vec3(0.047,0.021,0.009),abs(crossRoot));
        }
        // Split each quadrant on the diagonal. Cull whole props by anchor,
        // never individual vertices (the root ribbon varies in both axes).
        float beyond = max(-along,along-len);
        bool root = tri>=128 && tri<148;
        float anchor = root ? max(-s-0.5,s+0.5-len) : beyond;
        float depth = root ? 0.6 : r;
        if (side<2 ? anchor>depth : anchor>=depth) {
            gl_Position = vec4(2,2,2,1);
            return;
        }
        // Bend the two half-strips through 45 degrees each. Keep the prop
        // offsets in world space so crowns and flowers retain their shape.
        if (beyond>0.0 && !root) {
            vec2 arc = radial(0.78539816*beyond/r)*r;
            along = along<0.0 ? -arc.y : len+arc.y;
            r = arc.x;
        }
        p = onSide(side,along,r);
        y = lawn(p)+h;
        p += offset;
        // Clamp blade tips as well as bases, including wind displacement.
        if (side==0) p.y=min(p.y,-0.015);
        if (side==1) p.y=max(p.y,u_mapSize.y+0.015);
        if (side==2) p.x=min(p.x,-0.015);
        if (side==3) p.x=max(p.x,u_mapSize.x+0.015);
        // Cap the projected lift at the south rim, even at the very tip of a swaying blade.
        if (side==1) y=min(y,(p.y-u_mapSize.y-0.35)/max(0.76923,u_groundLift));
    }
    // Sink distant hedge rows behind the skyline instead of slicing crowns.
    if (u_horizon>0.0 && p.y<0.0) {
        y *= mix(1.0,0.32,smoothstep(2.0,4.0,u_groundLift)*smoothstep(3.0,9.0,-p.y));
        if (u_vista>=2) y -= 6.0*smoothstep(u_horizon-1.0,u_horizon+1.0,-p.y);
    }
    v_worldPos = vec3(p.x,y,p.y);
    gl_Position = u_viewProj * vec4(v_worldPos,1.0);
}
)GLSL";

constexpr const char* kMeadowApronFs = R"GLSL(
in vec3 v_tint;
uniform int u_vista;
uniform float u_horizon;
uniform int u_photo;
uniform sampler2DArray u_turf;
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
uniform vec4 u_snowParams;
uniform int u_hyperrealism;
uniform int u_volcano;
out vec4 fragColor;

// VOLCANO.LVL (#418): the backyard perimeter is charred into grey-brown ash and burnt scrub.
vec3 maVolcano(vec3 c) {
    if (u_volcano == 0) return c;
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    return mix(c, vec3(0.065) + vec3(l) * vec3(0.84, 0.76, 0.70), 0.94);
}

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

float randYard(float id) {
    float a = fract(id * 0.1031);
    a *= a + 33.33;
    return fract(a * (a + a));
}

vec3 maAces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 maToSrgb(vec3 c) {
    return mix(12.92 * c, 1.055 * pow(max(c, 0.0), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}

vec3 bankGravel(vec2 p, vec3 dirt, float aa) {
    vec2 cell = mat2(0.8,0.6,-0.6,0.8)*p*9.6;
    vec2 id = floor(cell);
    float a = maHash(id);
    vec2 jitter = vec2(maHash(id+3.7),maHash(id-7.2))-0.5;
    vec2 peb = (fract(cell)-0.5+0.48*jitter)*vec2(0.94,1.24);
    float mask = smoothstep(0.47,0.93,a)*(1.0-smoothstep(0.04,0.17+0.13*a,length(peb)));
    return mix(dirt,vec3(0.17,0.134,0.105)*(0.83-peb.y+0.52*jitter.x),mask*aa);
}

// Pushes the soil/turf boundary in and out so the playable rectangle never meets a ruled line.
float edgeWarp(vec2 p) {
    return 1.25*(maNoise(p*0.55+vec2(4.7,1.3))-0.5)+0.55*(maNoise(p*1.9+vec2(9.1,6.2))-0.5);
}

// Damp, darkened soil with moss patches along the boundary.
vec3 dampSoil(vec2 p, vec3 dirt, float dist, float aa) {
    float damp = smoothstep(2.6,0.2,dist)*(0.55+0.45*maNoise(p*2.3));
    dirt *= 1.0-0.38*damp;
    float moss = smoothstep(0.58,0.78,maNoise(p*3.7+vec2(2.1,8.8)))*smoothstep(3.2,0.3,dist);
    return mix(dirt,vec3(0.045,0.085,0.018)*(0.7+0.6*maNoise(p*17.0)),moss*0.78*aa);
}

// Clover-rich patches in the mid yard.
vec3 midYard(vec2 p, vec3 base, float dist) {
    float clover = smoothstep(0.60,0.74,maNoise(p*0.9+vec2(6.2,1.1)))*smoothstep(2.5,5.0,dist);
    return mix(base,base*vec3(0.74,1.14,0.70)+vec3(0.0,0.02,0.0),clover*0.7);
}

// Scattered dried leaves on soil and turf out to the hedgerow.
vec3 leafLitter(vec2 p, vec3 col, float dist, float aa) {
    vec2 cell = mat2(0.6,-0.8,0.8,0.6)*p*7.3;
    vec2 id = floor(cell);
    float h = maHash(id+17.0);
    vec2 jj = vec2(maHash(id+3.1),maHash(id-5.9))-0.5;
    vec2 q = (fract(cell)-0.5-0.4*jj)*vec2(1.0,2.2);
    float leaf = step(0.82,h)*(1.0-smoothstep(0.05,0.2,length(q)))*smoothstep(11.0,0.5,dist)*aa;
    return mix(col,mix(vec3(0.27,0.13,0.04),vec3(0.13,0.075,0.03),maHash(id+8.0)),leaf*0.8);
}

// Cool, shaded falloff toward the hedgerow so the arena sits inside a larger yard.
vec3 deepShade(vec3 lit, float dist) {
    return lit*mix(vec3(1.0),vec3(0.40,0.50,0.46),smoothstep(8.0,38.0,dist));
}
)GLSL" R"GLSL(
void main() {
    vec2 p = v_worldPos.xz;
    vec2 outDelta = max(max(-p, p - u_mapSize), vec2(0.0));
    float borderDist = length(outDelta);

    // The atmospheric pass fills beyond the north hedge at shallow pitches.
    if (u_vista==1 && u_horizon>0.0 && -p.y>u_horizon+0.7*maNoise(p*0.3)) discard;
    vec3 haze = vec3(0.62,0.61,0.42) * (u_skyColor * 0.52 + u_keyColor * 0.15);
    float mist = 0.28*smoothstep(4.0,9.5,borderDist)+0.72*smoothstep(8.0,34.0,borderDist);
    if (u_vista>=2) {
        vec3 color = v_tint;
        vec2 rockUV = p+v_worldPos.y*vec2(0.58,0.89);
        float grit = maNoise(rockUV*31.0);
        if (borderDist<2.0) {
            float seam = abs(maNoise(rockUV*5.3+0.23*grit)-0.5);
            color *= (0.56+0.88*grit)*(0.48+0.52*smoothstep(0.0,0.052,seam));
            if (color.r>color.g && color.b>0.55*color.g)
                color = mix(color,vec3(0.068,0.103,0.021),smoothstep(0.58,0.85,maNoise(p*6.7)+0.19*grit));
        } else {
            color *= 0.54+maNoise(rockUV*8.0)*0.73+0.31*grit;
        }
        color = mix(color,vec3(0.72,0.81,0.92),u_snowParams.x*0.55);
        color *= u_keyColor*0.26 + u_skyColor*0.25*u_lightMix.x;
        color = mix(color,haze,mist*mix(1.0,0.2,smoothstep(8.0,12.0,borderDist)))*u_lightMix.z;
        color *= 1.0-0.3*smoothstep(10.0,26.0,borderDist);
        float opacity = 1.0;
        if (u_flyoverFog.a > 0.0) {
            float fog = smoothstep(u_flyoverFogDist.x, u_flyoverFogDist.y, length(v_worldPos-u_cameraPos));
            color = mix(color, u_flyoverFog.rgb, fog*0.82);
            opacity = 1.0-smoothstep(0.65,1.0,fog);
            if (opacity < 0.01) discard;
        }
        color = maVolcano(color);
        fragColor = vec4(u_hyperrealism!=0 ? color : maToSrgb(maAces(color)),opacity);
        return;
    }
)GLSL" R"GLSL(
    float fw = max(length(fwidth(p)), 1e-4);
    float aaFine = 1.0 - smoothstep(0.08, 0.28, fw);
    float aaMed = 1.0 - smoothstep(0.18, 0.62, fw);

    // Only the narrow bank needs a second photo sample. Keep the
    // layered meadow for the procedural fallback and the showcase.
    if (u_vista==1 && u_photo!=0) {
        float lod = max(0.0,log2(fw*0.22*float(textureSize(u_turf,0).x)));
        float patchNoise = maNoise(p*1.56);
        float grit = maNoise(p*8.2);
        // The maximum combined warp is 1.4 tiles. Skip both warp noises
        // beyond the bank and leaf hashes past the last visible litter.
        float edge = borderDist;
        if (borderDist<3.0) edge += 0.55*(patchNoise-0.5)+0.45*(grit-0.5)+edgeWarp(p);
        vec3 turf = textureLod(u_turf,vec3(p*0.24,2.0),lod).rgb;
        vec3 base = turf*vec3(0.89,1.26,0.66)+vec3(0.029,0.05,0.009);
        base = midYard(p,base,borderDist);
        if (edge<1.6) {
            vec3 dirt = textureLod(u_turf,vec3(p*0.31,1.0),lod).rgb;
            dirt = bankGravel(p,dirt*vec3(1.19,1.02,0.91),aaFine);
            dirt = dampSoil(p,dirt,borderDist,aaFine);
            dirt *= 0.31+0.65*smoothstep(0.0,0.31,borderDist);
            base = mix(dirt,base,smoothstep(0.59,1.51,edge));
        }
        if (borderDist<11.0) base = leafLitter(p,base,borderDist,aaFine);
        float shade = 0.43+0.64*patchNoise+0.35*grit;
        vec3 lit = base*shade*(u_keyColor*0.25+u_skyColor*0.23*u_lightMix.x);
        lit = mix(lit,vec3(0.65,0.74,0.86),u_snowParams.x*0.85);
        lit = deepShade(lit,borderDist);
        fragColor = vec4(mix(lit,haze*0.5,mist*0.55)*u_lightMix.z,1.0);
        return;
    }
)GLSL" R"GLSL(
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
                float dotM = (1.0-smoothstep(0.04, 0.11, fd)) * patchMask * aaMed;
                vec3 petalCol = (fRnd > 0.89) ? vec3(0.76, 0.64, 0.16) : vec3(0.74, 0.76, 0.70);
                albedo = mix(albedo, petalCol, dotM * 0.52);
            }
        }
)GLSL" R"GLSL(
    }

    if (u_vista==1) {
        vec3 turf = texture(u_turf,vec3(p1*0.59,0.0)).rgb;
        float fleck = maNoise(p2*vec2(21.0,12.0)+tuft);
        albedo *= (0.73+0.18*turf.r+0.31*fleck)*vec3(0.90,0.92,1.05);
        albedo *= (0.69+0.55*clump+0.36*(blades-0.5))*(0.70+0.42*sweep);
        vec3 dirt = texture(u_turf,vec3(p2*0.38,0.0)).rgb;
        dirt = vec3(0.14,0.077,0.039)*(0.6+dirt.r);
        dirt = dampSoil(p,bankGravel(p,dirt,aaFine),borderDist,aaFine);
        dirt *= 0.31+0.69*smoothstep(0.0,0.26,borderDist);
        albedo = mix(dirt,midYard(p,albedo,borderDist),smoothstep(0.52,1.43,borderDist+0.57*(tuft+blades-1.0)+edgeWarp(p)));
        albedo = leafLitter(p,albedo,borderDist,aaFine);
        // Local contact occlusion stays on the lawn and never enters the gameplay shadow atlas.
        bool horizontal = p.y<0.0 || p.y>u_mapSize.y;
        float side = horizontal ? step(0.0,p.y) : 2.0+step(0.0,p.x);
        float s = horizontal ? p.x : p.y;
        float dist = horizontal ? outDelta.y : outDelta.x;
        float seed = floor(s)+side*713.0+171.0;
        float a = randYard(seed+11.4);
        float b = randYard(seed+0.8);
        vec2 delta = vec2(fract(s)-0.5-(b-0.5)*0.56,dist-0.49-0.78*b*b);
        float sectionFade = smoothstep(0.0,0.10,min(fract(s),1.0-fract(s)));
        albedo *= mix(1.0,0.29+0.71*smoothstep(0.0,0.14+0.48*a,length(delta)),sectionFade);
)GLSL" R"GLSL(
    } else {
        float d = (borderDist-0.08)/0.10;
        float lip = (borderDist-0.28)/0.15;
        albedo = mix(albedo,vec3(0.075,0.054,0.038),exp(-d*d)*0.84);
        albedo *= (0.76+0.24*smoothstep(0.0,0.65,borderDist))*(1.0+0.10*exp(-lip*lip));
    }
)GLSL" R"GLSL(
    if (u_snowParams.x > 0.001) {
        float sCov = clamp(u_snowParams.x, 0.0, 1.0);
        float snowDrift = smoothstep(0.22, 0.76, macro * 0.56 + clump * 0.32 + tuft * 0.12) * sCov;
        vec3 snowTurf = mix(vec3(0.50, 0.62, 0.80), vec3(0.84, 0.90, 0.97), clamp(macro * 0.6 + sweep * 0.4, 0.0, 1.0));
        albedo = mix(albedo * vec3(0.76, 0.82, 0.92), snowTurf, snowDrift * 0.84);
    }

    // Synchronized rotated drifting sunlit cloud shadows & warm sunbeams matching playable terrain
    vec2 cloudP = r1 * (p * 0.046) - vec2(u_time * 0.030, u_time * 0.017);
    float cA = maNoise(cloudP);
    float cB = maNoise(r2 * cloudP * 2.05 + vec2(5.7, 11.3));
    float cloudLit = smoothstep(0.32, 0.74, cA * 0.66 + cB * 0.34);
    float sunMod = mix(0.78, 1.14, cloudLit);
    vec3 sunTint = mix(vec3(0.91, 0.96, 1.08), vec3(1.07, 1.01, 0.91), cloudLit);

    vec3 N = normalize(vec3((tuft - 0.5) * 0.12 + (clump - 0.5) * 0.08, 1.0, (blades - 0.5) * 0.12));
    if (u_vista==1) {
        vec3 face = normalize(cross(dFdx(v_worldPos),dFdy(v_worldPos)));
        // Suppress faceted shading on the distant, sparsely tessellated strips.
        N = normalize(N+(face*sign(face.y)-vec3(0,1,0))*(1.0-smoothstep(4.0,10.0,borderDist)));
    }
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

    if (u_vista==1) lit = mix(deepShade(lit,borderDist),haze*0.48,mist*0.66);
    lit = maVolcano(lit);
    vec3 outCol = u_hyperrealism != 0 ? lit * 1.06 * u_lightMix.z : maToSrgb(maAces(lit * 1.06 * u_lightMix.z));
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
