// Binding offsets follow the existing material samplers in each pipeline.
#define PHOTO_PAIR(type, name, slot, tex, samp) \
    [[vk::combinedImageSampler]][[vk::binding(slot, 2)]] type name : register(tex, space2); \
    [[vk::combinedImageSampler]][[vk::binding(slot, 2)]] SamplerState name##_s : register(samp, space2)

#ifdef PHOTO_TERRAIN
PHOTO_PAIR(Texture2DArray<float4>, plates, 3, t3, s3);
PHOTO_PAIR(Texture2DArray<float4>, normals, 4, t4, s4);
PHOTO_PAIR(Texture2DArray<float4>, surfaces, 5, t5, s5);
PHOTO_PAIR(Texture2D<float4>, garden, 6, t6, s6);
#elif defined(PHOTO_SKY)
PHOTO_PAIR(Texture2D<float4>, garden, 0, t0, s0);
#else
PHOTO_PAIR(Texture2DArray<float4>, plates, 2, t2, s2);
PHOTO_PAIR(Texture2DArray<float4>, normals, 3, t3, s3);
PHOTO_PAIR(Texture2DArray<float4>, surfaces, 4, t4, s4);
PHOTO_PAIR(Texture2D<float4>, garden, 5, t5, s5);
#endif
#undef PHOTO_PAIR

float3 garden_light(float3 dir, float mip) {
    float2 uv = float2(atan2(dir.z, dir.x) * (0.5f / kPi) + 0.5f,
                       acos(clamp(dir.y, -1.0f, 1.0f)) / kPi);
    float3 light = garden.SampleLevel(garden_s, uv, mip).rgb;
    return light / (1.0f + light * 0.18f);
}

float3 garden_ibl(float3 n, float3 v, float rough, float3 albedo) {
    float fresnel = 0.045f + 0.955f * pow(1.0f - saturate(dot(n, v)), 5.0f);
    return garden_light(reflect(-v, n), max(1.0f, rough * 6.0f)) * fresnel * (1.0f - rough) * 0.45f
         + garden_light(n, 6.0f) * albedo * 0.16f;
}
