// Fragment-stage shadow map lookup shared by the terrain, model and water passes.
// Fragment sampled texture slot 0 is always the shadow depth map with a comparison sampler.

#ifndef ANTS_GPU3D_SHADOW_HLSLI
#define ANTS_GPU3D_SHADOW_HLSLI

#include "gpu3d_common.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float> u_shadow_map : register(t0, space2);

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerComparisonState u_shadow_samp : register(s0, space2);

// Crisp PCF (Stage 2D): a centre tap plus a deterministic 12-tap Poisson disc of 1.5 texels (each tap is a
// bilinear 2x2 hardware comparison -> smooth penumbrae with cross-API D3D12/Vulkan/Metal bit-near parity).
static const float2 kGpu3dPoisson[12] = {
    float2(-0.326f, -0.406f), float2(-0.840f, -0.074f), float2(-0.696f, 0.457f), float2(-0.203f, 0.621f),
    float2(0.962f, -0.195f),  float2(0.473f, -0.480f),  float2(0.519f, 0.767f),  float2(0.185f, -0.893f),
    float2(0.507f, 0.064f),   float2(0.896f, 0.412f),   float2(-0.322f, -0.933f), float2(-0.792f, -0.598f)};

float gpu3d_shadow(float4 light_clip, float n_dot_l) {
    if (u_sky_color.w < 0.5f) return 1.0f;
    float3 sc = gpu3d_shadow_coord(light_clip);
    if (sc.x <= 0.0f || sc.x >= 1.0f || sc.y <= 0.0f || sc.y >= 1.0f || sc.z >= 1.0f) return 1.0f;
    float texel = u_key_color.w;
    float bias = 0.00048f + 0.0012f * (1.0f - saturate(n_dot_l));
    float z = sc.z - bias;
    float vis = u_shadow_map.SampleCmpLevelZero(u_shadow_samp, sc.xy, z) * 2.0f;
    [unroll] for (int i = 0; i < 12; ++i) {
        vis += u_shadow_map.SampleCmpLevelZero(u_shadow_samp, sc.xy + kGpu3dPoisson[i] * (1.5f * texel), z);
    }
    vis *= (1.0f / 14.0f);
    return lerp(1.0f, vis, u_key_dir.w);
}

#endif  // ANTS_GPU3D_SHADOW_HLSLI
