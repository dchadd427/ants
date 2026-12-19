// Stage 2B instanced PBR model pass (ants, items, map props) mirroring the OpenGL shaders_3d_pbr.inc
// layout: rigid-node GLB vertices skinned through an RGBA32F pose texture (3 texels = one 3x4 node
// matrix per row, rows = animation frames, interpolated between two rows), per-instance yaw / scale /
// team, team-tinted materials, a 2D-array albedo atlas and PCF shadows.
// Entry points: vs_model, vs_model_shadow, ps_model.

#include "gpu3d_shadow.hlsli"
#include "gpu3d_photo.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
Texture2D<float4> u_pose_tex : register(t0, space0);

[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
SamplerState u_pose_samp : register(s0, space0);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
Texture2DArray<float4> u_model_albedo : register(t1, space2);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
SamplerState u_model_albedo_samp : register(s1, space2);

struct ModelIn {
    [[vk::location(0)]] float3 pos        : TEXCOORD0;
    [[vk::location(1)]] float3 normal     : TEXCOORD1;
    [[vk::location(2)]] float2 uv         : TEXCOORD2;
    [[vk::location(3)]] float4 color      : TEXCOORD3;
    [[vk::location(4)]] uint4  meta       : TEXCOORD4;  // x = node, y = team slot (0 none, 1 primary, 2 dark), z = material, w = flags (bit0 has uv)
    [[vk::location(5)]] float4 pos_yaw    : TEXCOORD5;  // xyz = world position, w = yaw (radians)
    [[vk::location(6)]] float4 anim_scale : TEXCOORD6;  // x = pose row (fractional), y = last row of the clip, z = scale, w = unused
    [[vk::location(7)]] float4 team_meta  : TEXCOORD7;  // x = team id (0..3), y = tint strength, z = underwater tint allowed (0/1), w = local water surface y
};

struct ModelOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 world_pos  : TEXCOORD0;
    [[vk::location(1)]] float3 normal     : TEXCOORD1;
    [[vk::location(2)]] float4 color      : TEXCOORD2;
    [[vk::location(3)]] float2 uv         : TEXCOORD3;
    [[vk::location(4)]] float4 light_clip : TEXCOORD4;
    [[vk::location(5)]] nointerpolation uint4 meta : TEXCOORD5;
    [[vk::location(6)]] float4 team       : TEXCOORD6;
};

float4 pose_texel(float x, float row) {
    float2 uv = float2((x + 0.5f) * u_pose.z, (row + 0.5f) * u_pose.w);
    return u_pose_tex.SampleLevel(u_pose_samp, uv, 0.0f);
}

void pose_transform(uint node, float row_f, float row_cap, inout float3 p, inout float3 n) {
    if (u_pose.y < 0.5f) return;
    float max_row = u_pose.y - 1.0f;
    float pr = clamp(row_f, 0.0f, max_row);
    float ra = floor(pr);
    float cap = clamp(floor(row_cap + 0.5f), ra, max_row);
    float rb = min(ra + 1.0f, cap);
    float f = pr - ra;
    float bx = float(node) * 3.0f;
    float4 r0 = lerp(pose_texel(bx + 0.0f, ra), pose_texel(bx + 0.0f, rb), f);
    float4 r1 = lerp(pose_texel(bx + 1.0f, ra), pose_texel(bx + 1.0f, rb), f);
    float4 r2 = lerp(pose_texel(bx + 2.0f, ra), pose_texel(bx + 2.0f, rb), f);
    float4 p4 = float4(p, 1.0f);
    p = float3(dot(r0, p4), dot(r1, p4), dot(r2, p4));
    // Rigid / uniformly scaled nodes: the upper 3x3 rotates normals correctly after renormalising.
    n = float3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n));
}

float3 instance_world(ModelIn input, out float3 world_n) {
    float3 p = input.pos;
    float3 n = input.normal;
    pose_transform(input.meta.x, input.anim_scale.x, input.anim_scale.y, p, n);
    float c = cos(input.pos_yaw.w);
    float s = sin(input.pos_yaw.w);
    float3 rp = float3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z) * input.anim_scale.z;
    world_n = normalize(float3(c * n.x + s * n.z, n.y, -s * n.x + c * n.z));
    return rp + input.pos_yaw.xyz;
}

ModelOut vs_model(ModelIn input) {
    ModelOut o;
    float3 wn;
    float3 wp = instance_world(input, wn);
    o.world_pos = wp;
    o.normal = wn;
    o.color = input.color;
    o.uv = input.uv;
    o.meta = input.meta;
    o.team = input.team_meta;
    o.light_clip = mul(u_light_view_proj, float4(wp, 1.0f));
    o.position = mul(u_view_proj, float4(wp, 1.0f));
    return o;
}

float4 vs_model_shadow(ModelIn input) : SV_Position {
    float3 wn;
    float3 wp = instance_world(input, wn);
    return mul(u_light_view_proj, float4(wp, 1.0f));
}

float4 ps_model(ModelOut input) : SV_Target0 {
    float4 mat = u_materials[input.meta.z & 7u];
    float3 albedo = input.color.rgb;
    if ((input.meta.w & 1u) != 0u) {
        float layer = (input.meta.w >= 2u) ? float((input.meta.w >> 1u) - 1u) : mat.w;
        if (layer >= 0.0f) {
            float4 tex = u_model_albedo.Sample(u_model_albedo_samp, float3(input.uv, layer));
            clip(tex.a - 0.35f);
            albedo *= tex.rgb;
        }
    }
    // Temper the saturated green in the grass/clover GLBs before the AgX vibrance lift.
    if (input.meta.y == 0u && input.team.y == 0.0f && input.team.z == 0.0f) {
        float leaf = smoothstep(0.015f, 0.12f, albedo.g - max(albedo.r, albedo.b));
        float luma = dot(albedo, float3(0.2126f, 0.7152f, 0.0722f));
        albedo = lerp(albedo, lerp(albedo, luma.xxx, 0.31f) * float3(0.63f, 0.49f, 0.42f), leaf);
    }
    bool shell = input.meta.y == 1u || input.meta.y == 2u;
    if (shell) {
        float3 team = u_team_colors[uint(input.team.x) & 3u].rgb;
        if (input.meta.y == 2u) team *= 0.45f;
        albedo = lerp(albedo, albedo * team * 1.6f, saturate(input.team.y));
    }
    if (input.meta.y == 3u && input.team.w > 0.5f) albedo = u_team_colors[uint(input.team.x) & 3u].rgb;
    if (input.meta.y == 4u) {
        float3 soilUV = float3(input.world_pos.xz * 0.37f + input.world_pos.y * 0.18f, 0);
        if (input.team.w > 0.5f) albedo = lerp(albedo, u_team_colors[uint(input.team.x) & 3u].rgb, 0.32f);
        if (u_environment.x > 0.5f) albedo *= 0.43f + 3.0f * plates.Sample(plates_s, soilUV).rgb;
        mat.y = 0.88f;
    }
    float3 n = normalize(input.normal);
    if (input.team.z < -0.5f) {
        float2 uv = (input.world_pos.xz + float2(0.53f, 0.82f) * input.world_pos.y) * 0.55f;
        float grain = gpu3d_noise(uv * 48.0f);
        albedo *= 0.45f + grain;
        if (input.team.z < -1.5f) albedo *= float3(0.22f, 0.18f, 0.17f);
        else if (u_environment.x > 0.5f) {
            albedo *= 0.52f + 8.0f * plates.Sample(plates_s, float3(uv, 2)).rgb;
            float2 leaves = normals.Sample(normals_s, float3(uv, 2)).xy - 0.5f;
            n = normalize(n + float3(leaves.x, 0.0f, leaves.y));
        }
    }
    float3 v = normalize(u_eye_pos.xyz - input.world_pos);
    if (u_environment.x > 0.5f && shell) {
        float3 uv = float3(input.uv * 3.0f, 3.0f);
        float3 grain = normals.Sample(normals_s, uv).xyz * 2.0f - 1.0f;
        float3 axis = abs(n.y) < 0.95f ? float3(0,1,0) : float3(1,0,0);
        float3 tangent = normalize(cross(n, axis));
        n = normalize(n + (grain.x * tangent + grain.y * cross(n, tangent)) * 0.22f);
        albedo *= 0.72f + 0.56f * plates.Sample(plates_s, uv).rgb;
        mat.y = lerp(mat.y, surfaces.Sample(surfaces_s, uv).r, 0.52f);
    }
    float shadow = gpu3d_shadow(input.light_clip, dot(n, normalize(u_key_dir.xyz)));
    float3 color = gpu3d_shade(albedo, n, v, mat.x, mat.y, shadow) + albedo * mat.z;
    if (u_environment.x > 0.5f) color += garden_ibl(n, v, mat.y, albedo);
    // Submerged swimmers (#406 parity): a light aqua cast and gentle chromatic residual only, so the body, oxygen
    // tank, snorkel and flippers stay readable through the clear pond.
    if (input.team.z > 0.5f && input.world_pos.y < input.team.w) {
        float depth = min(input.team.w - input.world_pos.y, 1.2f);
        color *= exp(-float3(0.85f, 0.30f, 0.0f) * depth);
        float k = clamp(0.05f + (1.0f - exp(-depth * 1.6f)) * 0.30f, 0.0f, 0.42f);
        color = lerp(color * float3(0.72f, 0.93f, 1.10f), float3(0.06f, 0.26f, 0.60f) * (u_sky_color.rgb + 0.35f), k);
        color *= 0.85f + 0.5f * gpu3d_caustics(input.world_pos.xz, u_scene_fs.y) * exp(-depth * 2.0f);
    }
    return float4(gpu3d_apply_fog(color, input.world_pos), 1.0f);
}
