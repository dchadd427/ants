// Stage 2B terrain pass: heightfield grid displaced in the vertex stage from an R16_UNORM elevation
// texture, PBR-lit with a 4-layer albedo 2D-array (grass, dirt, rock, sand) and PCF shadows.
// Entry points: vs_terrain, vs_terrain_shadow, ps_terrain.

#include "gpu3d_shadow.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
Texture2D<float4> u_height_tex : register(t0, space0);

[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
SamplerState u_height_samp : register(s0, space0);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
Texture2DArray<float4> u_albedo_array : register(t1, space2);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
SamplerState u_albedo_samp : register(s1, space2);

struct TerrainIn {
    [[vk::location(0)]] float2 cell : TEXCOORD0;  // grid corner in [0, cells]
};

struct TerrainOut {
    float4 position    : SV_Position;
    [[vk::location(0)]] float3 world_pos   : TEXCOORD0;
    [[vk::location(1)]] float3 normal      : TEXCOORD1;
    [[vk::location(2)]] float4 light_clip  : TEXCOORD2;
};

float terrain_height_at(float2 xz) {
    float2 uv = xz / float2(u_cam_right.w, u_cam_up.w);
    return u_height_tex.SampleLevel(u_height_samp, uv, 0.0f).r * u_terrain.x;
}

float3 terrain_world(float2 cell) {
    float2 xz = cell / max(u_terrain.y, 1.0f) * float2(u_cam_right.w, u_cam_up.w);
    return float3(xz.x, terrain_height_at(xz), xz.y);
}

TerrainOut vs_terrain(TerrainIn input) {
    TerrainOut o;
    float3 wp = terrain_world(input.cell);
    float2 step_xz = float2(u_terrain.z * u_cam_right.w, u_terrain.w * u_cam_up.w);
    float hl = terrain_height_at(wp.xz - float2(step_xz.x, 0.0f));
    float hr = terrain_height_at(wp.xz + float2(step_xz.x, 0.0f));
    float hd = terrain_height_at(wp.xz - float2(0.0f, step_xz.y));
    float hu = terrain_height_at(wp.xz + float2(0.0f, step_xz.y));
    o.normal = normalize(float3((hl - hr) / (2.0f * step_xz.x), 1.0f, (hd - hu) / (2.0f * step_xz.y)));
    o.world_pos = wp;
    o.light_clip = mul(u_light_view_proj, float4(wp, 1.0f));
    o.position = mul(u_view_proj, float4(wp, 1.0f));
    return o;
}

float4 vs_terrain_shadow(TerrainIn input) : SV_Position {
    return mul(u_light_view_proj, float4(terrain_world(input.cell), 1.0f));
}

float4 ps_terrain(TerrainOut input) : SV_Target0 {
    float3 n = normalize(input.normal);
    float3 v = normalize(u_eye_pos.xyz - input.world_pos);
    float slope = 1.0f - saturate(n.y);
    float h01 = input.world_pos.y / max(u_scene_fs.x, 1e-3f);
    float2 tuv = input.world_pos.xz * 0.5f;
    float3 grass = u_albedo_array.Sample(u_albedo_samp, float3(tuv, 0.0f)).rgb;
    float3 dirt  = u_albedo_array.Sample(u_albedo_samp, float3(tuv, 1.0f)).rgb;
    float3 rock  = u_albedo_array.Sample(u_albedo_samp, float3(tuv * 0.7f, 2.0f)).rgb;
    float3 sand  = u_albedo_array.Sample(u_albedo_samp, float3(tuv, 3.0f)).rgb;
    float w_sand = saturate((u_eye_pos.w + 0.12f - input.world_pos.y) * 6.0f);
    float w_rock = saturate((slope - 0.28f) * 4.0f);
    float w_dirt = saturate((h01 - 0.55f) * 3.0f) * (1.0f - w_rock);
    float3 albedo = lerp(lerp(lerp(grass, dirt, w_dirt), rock, w_rock), sand, w_sand);
    float roughness = lerp(0.92f, 0.78f, w_rock);
    float n_l = dot(n, normalize(u_key_dir.xyz));
    float shadow = gpu3d_shadow(input.light_clip, n_l);
    float3 color = gpu3d_shade(albedo, n, v, 0.0f, roughness, shadow);
    return float4(gpu3d_apply_fog(color, input.world_pos), 1.0f);
}
