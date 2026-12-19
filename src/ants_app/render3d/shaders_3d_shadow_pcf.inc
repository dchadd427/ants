// Included by the PBR and ground fragment shader strings. Keep the sampler and
// coordinates highp via the ES fragment defaults in preprocess_glsl().
constexpr const char* kWebShadowPcf = R"GLSL(
#if defined(ANTS_WEBGL)
// Castano PCF pairs adjacent texels into linear depth comparisons. Keep the
// offsets in the sampled map's own texels so the weights vary continuously.
float shadowPcf3(sampler2DShadow depthMap, vec2 uv, float z, float texel) {
    vec2 f = fract(uv / max(texel, 1e-6) + 0.5);
    float uw0 = 3.0 - 2.0 * f.x;
    float uw1 = 1.0 + 2.0 * f.x;
    float u0 = ((2.0 - f.x) / uw0 - 1.0 - f.x) * texel;
    float u1 = (f.x / uw1 + 1.0 - f.x) * texel;
    float vw0 = 3.0 - 2.0 * f.y;
    float vw1 = 1.0 + 2.0 * f.y;
    float v0 = ((2.0 - f.y) / vw0 - 1.0 - f.y) * texel;
    float v1 = (f.y / vw1 + 1.0 - f.y) * texel;
    float vis = uw0 * vw0 * texture(depthMap, vec3(uv + vec2(u0, v0), z))
              + uw1 * vw0 * texture(depthMap, vec3(uv + vec2(u1, v0), z))
              + uw0 * vw1 * texture(depthMap, vec3(uv + vec2(u0, v1), z))
              + uw1 * vw1 * texture(depthMap, vec3(uv + vec2(u1, v1), z));
    return vis * (1.0 / 16.0);
}

float shadowPcf5(sampler2DShadow depthMap, vec2 uv, float z, float texel) {
    vec2 f = fract(uv / max(texel, 1e-6) + 0.5);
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
    float vis = uw0 * vw0 * texture(depthMap, vec3(uv + vec2(u0, v0), z))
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
#endif
)GLSL";
