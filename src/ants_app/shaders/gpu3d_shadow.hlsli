// Fragment-stage shadow map lookup shared by the terrain, model and water passes.
// Fragment sampled texture slot 0 is always the shadow depth map with a comparison sampler.

#ifndef ANTS_GPU3D_SHADOW_HLSLI
#define ANTS_GPU3D_SHADOW_HLSLI

#include "gpu3d_common.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float> u_shadow_map : register(t0, space2);

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerComparisonState u_shadow_samp : register(s0, space2);

// 3x3 hardware-PCF (each tap is a bilinear 2x2 comparison), faded out past the map edges.
float gpu3d_shadow(float4 light_clip, float n_dot_l) {
    if (u_sky_color.w < 0.5f) return 1.0f;
    float3 sc = gpu3d_shadow_coord(light_clip);
    if (sc.x <= 0.0f || sc.x >= 1.0f || sc.y <= 0.0f || sc.y >= 1.0f || sc.z >= 1.0f) return 1.0f;
    float texel = u_key_color.w;
    float bias = 0.0015f + 0.0035f * (1.0f - saturate(n_dot_l));
    float z = sc.z - bias;
    float vis = 0.0f;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            vis += u_shadow_map.SampleCmpLevelZero(u_shadow_samp, sc.xy + float2(x, y) * texel, z);
        }
    }
    vis *= (1.0f / 9.0f);
    return lerp(1.0f, vis, u_key_dir.w);
}

#endif  // ANTS_GPU3D_SHADOW_HLSLI
