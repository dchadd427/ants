#include "gpu3d_common.hlsli"
#define PHOTO_SKY
#include "gpu3d_photo.hlsli"

struct SkyIn {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

float4 ps_sky(SkyIn input) : SV_Target0 {
    float2 uv = input.uv;
    float altitude = saturate((1.0f - uv.y) * 0.84f + u_environment.y - 0.88f);
    float3 sky = lerp(u_fog_color.rgb, float3(0.23f, 0.44f, 0.74f), altitude);
    if (u_environment.x > 0.5f) {
        float3 dir = normalize(float3(uv.x - 0.5f, altitude + 0.12f, -1.0f));
        sky = lerp(sky, garden_light(dir, 3.0f), altitude * 0.48f);
    }
    return float4(sky, 1.0f);
}
