// Included by the PBR and ground fragment shader strings. Every shadow coordinate,
// depth and bias value is explicitly highp (also the ES default in preprocess_glsl()).
constexpr const char* kShadowPcf = R"GLSL(
// Castano PCF pairs adjacent texels into linear depth comparisons. Keep the
// offsets in the sampled map's own texels so the weights vary continuously.
highp float shadowPcf3(highp sampler2DShadow depthMap, highp vec2 uv, highp float z, highp float texel) {
    highp vec2 f = fract(uv / max(texel, 1e-6) + 0.5);
    // [1 1 1] convolved with linear interpolation. A single changing
    // depth texel contributes at most 1/9 instead of 1/4.
    highp vec2 w0 = 2.0 - f;
    highp vec2 w1 = 1.0 + f;
    highp vec2 a = uv + (1.0 / w0 - 1.0 - f) * texel;
    highp vec2 b = uv + (f / w1 + 1.0 - f) * texel;
    highp float vis = w0.x * w0.y * texture(depthMap, vec3(a, z))
                    + w1.x * w0.y * texture(depthMap, vec3(b.x, a.y, z))
                    + w0.x * w1.y * texture(depthMap, vec3(a.x, b.y, z))
                    + w1.x * w1.y * texture(depthMap, vec3(b, z));
    return vis * (1.0 / 9.0);
}

highp float shadowPcf5(highp sampler2DShadow depthMap, highp vec2 uv, highp float z, highp float texel) {
    highp vec2 f = fract(uv / max(texel, 1e-6) + 0.5);
    // [1 2 2 2 1] gives a 1/16 peak with the same nine hardware taps.
    // The middle pair always weighs 2 + 2, independent of subtexel phase.
    highp vec2 w0 = 3.0 - 2.0 * f;
    highp vec2 w2 = 1.0 + 2.0 * f;
    highp vec2 a = uv + ((2.0 - f) / w0 - 2.0 - f) * texel;
    highp vec2 b = uv + (0.5 - f) * texel;
    highp vec2 c = uv + (f / w2 + 2.0 - f) * texel;
    highp float vis = w0.x * w0.y * texture(depthMap, vec3(a, z))
                    + 4.0  * w0.y * texture(depthMap, vec3(b.x, a.y, z))
                    + w2.x * w0.y * texture(depthMap, vec3(c.x, a.y, z))
                    + w0.x * 4.0  * texture(depthMap, vec3(a.x, b.y, z))
                    + 16.0        * texture(depthMap, vec3(b, z))
                    + w2.x * 4.0  * texture(depthMap, vec3(c.x, b.y, z))
                    + w0.x * w2.y * texture(depthMap, vec3(a.x, c.y, z))
                    + 4.0  * w2.y * texture(depthMap, vec3(b.x, c.y, z))
                    + w2.x * w2.y * texture(depthMap, vec3(c, z));
    return vis * (1.0 / 64.0);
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

highp float filteredShadow(highp vec3 proj, highp vec3 dynProj, highp float cosLight, bool wide) {
    highp float z = proj.z - shadowBias(cosLight, u_shadowTexel, 0.00032);
    highp float staticSh = wide
        ? shadowPcf5(u_shadowMap, proj.xy, z, u_shadowTexel)
        : shadowPcf3(u_shadowMap, proj.xy, z, u_shadowTexel);
#if defined(ANTS_WEBGL)
    if (u_useShadowDynMap == 0 || shadowOutside(dynProj)) return staticSh;
    highp float zDyn = dynProj.z - shadowBias(cosLight, u_shadowDynTexel, 0.00050);
    highp float dynSh = wide
        ? shadowPcf5(u_shadowDynMap, dynProj.xy, zDyn, u_shadowDynTexel)
        : shadowPcf3(u_shadowDynMap, dynProj.xy, zDyn, u_shadowDynTexel);
    return min(staticSh, dynSh);
#else
    return staticSh;
#endif
}

// Ground receivers have no normal offset and share projected coordinates.
highp float filteredShadow(highp vec3 proj, highp float cosLight, bool wide) {
    return filteredShadow(proj, proj, cosLight, wide);
}

highp float filteredShadowNormal(highp vec3 wp, highp vec3 n, highp float cosLight, bool wide, highp float skip) {
    highp vec3 proj = shadowProject(wp + shadowNormalOffset(n, cosLight, u_shadowTexel, wide));
    if (shadowOutside(proj)) return 1.0;
    highp vec3 dynProj = proj;
#if defined(ANTS_WEBGL)
    if (u_useShadowDynMap != 0 && u_shadowDynTexel != u_shadowTexel) {
        dynProj = shadowProject(wp + shadowNormalOffset(n, cosLight, u_shadowDynTexel, wide));
    }
#endif
    if (skip > 0.0) {
        highp vec3 row2 = vec3(u_lightViewProj[0][2], u_lightViewProj[1][2], u_lightViewProj[2][2]);
        highp float depthSkip = 0.5 * skip * length(row2);
        proj.z -= depthSkip;
        dynProj.z -= depthSkip;
    }
    return filteredShadow(proj, dynProj, cosLight, wide);
}
)GLSL";
