// Shared HLSL 6.0 declarations for the Epic #339 Stage 2B SDL_GPU 3D passes.
// Compiled to DXIL (Direct3D 12) and SPIR-V (Vulkan) by tools/compile_gpu_shaders.py (dxc);
// MSL (Metal) is generated from the SPIR-V by spirv-cross with --msl-decoration-binding.
//
// SDL_GPU resource binding convention (SDL3/SDL_gpu.h, SDL_CreateGPUShader):
//   Vertex sampled textures:     DXIL (tN/sN, space0) | SPIR-V (set 0, binding N) | MSL texture(N)/sampler(N)
//   Vertex uniform buffers:      DXIL (bN, space1)    | SPIR-V (set 1, binding N) | MSL buffer(N)
//   Fragment sampled textures:   DXIL (tN/sN, space2) | SPIR-V (set 2, binding N) | MSL texture(N)/sampler(N)
//   Fragment uniform buffers:    DXIL (bN, space3)    | SPIR-V (set 3, binding N) | MSL buffer(N)
//   Vertex inputs:               TEXCOORDn <-> location n (explicit [[vk::location]])
//
// Conventions: world +Y up, 1 unit = 1 tile, clip space z in [0, 1] (the C++ side converts the
// OpenGL [-1, 1] camera matrices with gl_clip_to_gpu_clip), texture origin top-left. Matrices are
// column-major float4x4 exactly as Mat4f stores them, so mul(M, v) matches GLSL M * v.
// Every constant member is a float4 / float4x4 so the DXIL and SPIR-V layouts are byte-identical.

#ifndef ANTS_GPU3D_COMMON_HLSLI
#define ANTS_GPU3D_COMMON_HLSLI

[[vk::binding(0, 1)]]
cbuffer Gpu3dFrameVS : register(b0, space1) {
    float4x4 u_view_proj;        // camera, SDL_GPU clip space
    float4x4 u_light_view_proj;  // directional key light, SDL_GPU clip space
    float4 u_eye_time;           // xyz = eye position, w = time (seconds)
    float4 u_cam_right;          // xyz = billboard right axis, w = map width (tiles)
    float4 u_cam_up;             // xyz = billboard up axis, w = map height (tiles)
    float4 u_terrain;            // x = height scale, y = grid cells per side, z = 1/height_tex_w, w = 1/height_tex_h
    float4 u_pose;               // x = pose texture width (texels), y = pose rows, z = 1/width, w = 1/rows
};

[[vk::binding(0, 3)]]
cbuffer Gpu3dFrameFS : register(b0, space3) {
    float4 u_key_dir;            // xyz = unit vector towards the key light, w = shadow strength
    float4 u_key_color;          // rgb = key radiance, w = shadow map texel size (1/size)
    float4 u_sky_color;          // rgb = hemispheric sky ambient, w = shadows enabled (0/1)
    float4 u_ground_color;       // rgb = hemispheric ground ambient, w = unused
    float4 u_fog_color;          // rgb = distance fog color, w = fog density
    float4 u_eye_pos;            // xyz = eye position, w = water level
    float4 u_scene_fs;           // x = terrain height scale, y = time (seconds), z, w = unused
    float4 u_team_colors[4];     // rgb = team tint, w = unused
    float4 u_materials[8];       // x = metallic, y = roughness, z = emissive, w = albedo array layer (< 0: none)
};

static const float kPi = 3.14159265f;

float3 gpu3d_hemi_ambient(float3 n) {
    float t = saturate(n.y * 0.5f + 0.5f);
    return lerp(u_ground_color.rgb, u_sky_color.rgb, t);
}

// GGX / Smith-Schlick / Fresnel-Schlick directional key light plus hemispheric ambient.
float3 gpu3d_shade(float3 albedo, float3 n, float3 v, float metallic, float roughness, float shadow) {
    float3 l = normalize(u_key_dir.xyz);
    float3 h = normalize(l + v);
    float n_l = saturate(dot(n, l));
    float n_v = max(dot(n, v), 1e-4f);
    float n_h = saturate(dot(n, h));
    float v_h = saturate(dot(v, h));
    float a = max(roughness * roughness, 0.002f);
    float a2 = a * a;
    float d_den = n_h * n_h * (a2 - 1.0f) + 1.0f;
    float d = a2 / (kPi * d_den * d_den);
    float k = (roughness + 1.0f) * (roughness + 1.0f) * 0.125f;
    float g = (n_l / (n_l * (1.0f - k) + k)) * (n_v / (n_v * (1.0f - k) + k));
    float3 f0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);
    float3 f = f0 + (1.0f - f0) * pow(1.0f - v_h, 5.0f);
    float3 spec = (d * g) * f / max(4.0f * n_l * n_v, 1e-4f);
    float3 kd = (1.0f - f) * (1.0f - metallic);
    float3 direct = (kd * albedo / kPi + spec) * u_key_color.rgb * n_l * shadow;
    float3 ambient = gpu3d_hemi_ambient(n) * albedo * (1.0f - 0.5f * metallic);
    return direct * kPi + ambient;
}

float3 gpu3d_apply_fog(float3 color, float3 world_pos) {
    float dist = length(world_pos - u_eye_pos.xyz);
    float fog = 1.0f - exp(-u_fog_color.w * dist);
    return lerp(color, u_fog_color.rgb, saturate(fog));
}

float gpu3d_hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

// Light clip position -> shadow map UV (top-left origin) and depth.
float3 gpu3d_shadow_coord(float4 light_clip) {
    float3 ndc = light_clip.xyz / max(light_clip.w, 1e-6f);
    return float3(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f, ndc.z);
}

#endif  // ANTS_GPU3D_COMMON_HLSLI
