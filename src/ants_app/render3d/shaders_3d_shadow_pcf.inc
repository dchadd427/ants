// Included by the PBR and ground fragment shader strings. Every shadow coordinate,
// depth and bias value is explicitly highp (also the ES default in preprocess_glsl()).
constexpr const char* kShadowPcf = R"GLSL(
// Castano PCF pairs adjacent texels into linear depth comparisons. Keep the
// offsets in the sampled map's own texels so the weights vary continuously.
highp float shadowPcf3(highp sampler2DShadow depthMap, highp vec2 uv, highp float z, highp float texel) {
    highp vec2 f = fract(uv / max(texel, 1e-6) + 0.5);
    float uw0 = 3.0 - 2.0 * f.x;
    float uw1 = 1.0 + 2.0 * f.x;
    float u0 = ((2.0 - f.x) / uw0 - 1.0 - f.x) * texel;
    float u1 = (f.x / uw1 + 1.0 - f.x) * texel;
    float vw0 = 3.0 - 2.0 * f.y;
    float vw1 = 1.0 + 2.0 * f.y;
    float v0 = ((2.0 - f.y) / vw0 - 1.0 - f.y) * texel;
    float v1 = (f.y / vw1 + 1.0 - f.y) * texel;
    highp float vis = uw0 * vw0 * texture(depthMap, vec3(uv + vec2(u0, v0), z))
              + uw1 * vw0 * texture(depthMap, vec3(uv + vec2(u1, v0), z))
              + uw0 * vw1 * texture(depthMap, vec3(uv + vec2(u0, v1), z))
              + uw1 * vw1 * texture(depthMap, vec3(uv + vec2(u1, v1), z));
    return vis * (1.0 / 16.0);
}

highp float shadowPcf5(highp sampler2DShadow depthMap, highp vec2 uv, highp float z, highp float texel) {
    highp vec2 f = fract(uv / max(texel, 1e-6) + 0.5);
    float uw0 = 4.0 - 3.0 * f.x;
    float uw1 = 7.0;
    float uw2 = 1.0 + 3.0 * f.x;
    float u0 = ((3.0 - 2.0 * f.x) / uw0 - 2.0 - f.x) * texel;
    float u1 = ((3.0 + f.x) / uw1 - f.x) * texel;
    float u2 = (f.x / uw2 + 2.0 - f.x) * texel;
    float vw0 = 4.0 - 3.0 * f.y;
    float vw1 = 7.0;
    float vw2 = 1.0 + 3.0 * f.y;
    float v0 = ((3.0 - 2.0 * f.y) / vw0 - 2.0 - f.y) * texel;
    float v1 = ((3.0 + f.y) / vw1 - f.y) * texel;
    float v2 = (f.y / vw2 + 2.0 - f.y) * texel;
    highp float vis = uw0 * vw0 * texture(depthMap, vec3(uv + vec2(u0, v0), z))
              + uw1 * vw0 * texture(depthMap, vec3(uv + vec2(u1, v0), z))
              + uw2 * vw0 * texture(depthMap, vec3(uv + vec2(u2, v0), z))
              + uw0 * vw1 * texture(depthMap, vec3(uv + vec2(u0, v1), z))
              + uw1 * vw1 * texture(depthMap, vec3(uv + vec2(u1, v1), z))
              + uw2 * vw1 * texture(depthMap, vec3(uv + vec2(u2, v1), z))
              + uw0 * vw2 * texture(depthMap, vec3(uv + vec2(u0, v2), z))
              + uw1 * vw2 * texture(depthMap, vec3(uv + vec2(u1, v2), z))
              + uw2 * vw2 * texture(depthMap, vec3(uv + vec2(u2, v2), z));
    return vis * (1.0 / 144.0);
}

// One map width spans at most 0.625 normalized depth units.
// Scale the slope allowance with each map's texels and limit grazing offsets.
highp float shadowBias(highp float cosLight, highp float texel, highp float minimumBias) {
    highp float slope = clamp(2.5 * (1.0 - cosLight), 0.0, 1.5);
    return max(minimumBias, texel * slope);
}

// World-space width of one texel. Row 0 of the light matrix is right / halfExtent.
highp float shadowTexelWorld(highp float texel) {
    highp vec3 row0 = vec3(u_lightViewProj[0][0], u_lightViewProj[1][0], u_lightViewProj[2][0]);
    return 2.0 * texel / max(length(row0), 1e-6);
}

highp vec3 shadowProject(highp vec3 wp) {
    highp vec4 lp = u_lightViewProj * vec4(wp, 1.0);
    return lp.xyz / lp.w * 0.5 + 0.5;
}

bool shadowOutside(highp vec3 proj) {
    return proj.x <= 0.002 || proj.x >= 0.998 || proj.y <= 0.002 || proj.y >= 0.998 || proj.z >= 0.999;
}

// Normal offset for curved receivers. Depth bias alone cannot cover a PCF
// footprint at grazing light, so move the receiver off its own surface by a
// distance tied to the sampled map's texel and the kernel radius.
highp vec3 shadowNormalOffset(highp vec3 n, highp float cosLight, highp float texel, bool wide) {
    highp float grazing = 1.0 - max(cosLight, 0.0);
    highp float kernelTexels = wide ? 2.5 : 1.5;
    highp float texelWorld = shadowTexelWorld(texel);
    highp float offset = max(0.028 + 0.012 * grazing, texelWorld * (0.75 + (kernelTexels + 1.5) * grazing));
    return n * offset;
}

highp float filteredShadow(highp vec3 proj, highp float cosLight, bool wide) {
    highp float z = proj.z - shadowBias(cosLight, u_shadowTexel, 0.00032);
#if !defined(ANTS_WEBGL)
    // Desktop High already budgets nine compares. Use the wider kernel
    // on soft weather presets without stretching the texel spacing.
    wide = wide || (u_quality == 2 && u_shadowSoftness > 2.2);
#endif
    highp float staticSh;
    if (u_quality <= 0) {
        staticSh = texture(u_shadowMap, vec3(proj.xy, z));
    } else if (!wide) {
        staticSh = shadowPcf3(u_shadowMap, proj.xy, z, u_shadowTexel);
    } else {
        staticSh = shadowPcf5(u_shadowMap, proj.xy, z, u_shadowTexel);
    }
#if defined(ANTS_WEBGL)
    if (u_useShadowDynMap == 0) return staticSh;
    highp float zDyn = proj.z - shadowBias(cosLight, u_shadowDynTexel, 0.00050);
    highp float dynSh = u_quality <= 0
        ? texture(u_shadowDynMap, vec3(proj.xy, zDyn))
        : shadowPcf3(u_shadowDynMap, proj.xy, zDyn, u_shadowDynTexel);
    return min(staticSh, dynSh);
#else
    return staticSh;
#endif
}

// Mesh receivers. WebGL2 moving casters use a coarser map, so offset by the
// coarser of the two texels before projecting.
highp float filteredShadowNormal(highp vec3 wp, highp vec3 n, highp float cosLight, bool wide) {
    highp float texel = u_shadowTexel;
#if defined(ANTS_WEBGL)
    if (u_useShadowDynMap != 0) texel = max(texel, u_shadowDynTexel);
#endif
    highp vec3 proj = shadowProject(wp + shadowNormalOffset(n, cosLight, texel, wide));
    if (shadowOutside(proj)) return 1.0;
    return filteredShadow(proj, cosLight, wide);
}
)GLSL";
