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
    float4 u_world;              // x = surround margin (tiles), y = biome (0 garden, 1 canyon, 2 volcano), z = water surface y, w = lift
};

[[vk::binding(0, 3)]]
cbuffer Gpu3dFrameFS : register(b0, space3) {
    float4 u_key_dir;            // xyz = unit vector towards the key light, w = shadow strength
    float4 u_key_color;          // rgb = key radiance, w = shadow map texel size (1/size)
    float4 u_sky_color;          // rgb = hemispheric sky ambient, w = shadows enabled (0/1)
    float4 u_ground_color;       // rgb = hemispheric ground ambient, w = lift (render y of gameplay y = 0)
    float4 u_fog_color;          // rgb = distance fog color, w = fog density
    float4 u_eye_pos;            // xyz = eye position, w = water level
    float4 u_scene_fs;           // x = terrain height scale, y = time (seconds), z = map width, w = map height (tiles)
    float4 u_team_colors[4];     // rgb = team tint, w = unused
    float4 u_materials[8];       // x = metallic, y = roughness, z = emissive, w = albedo array layer (< 0: none)
    float4 u_environment;        // photo set loaded, camera up Y, reserved
    float4 u_world_fs;           // x = surround margin (tiles), y = biome (0 garden, 1 canyon, 2 volcano), z = water surface y, w = wet bank + caustics
};

static const float kPi = 3.14159265f;

float3 gpu3d_hemi_ambient(float3 n) {
    float t = saturate(n.y * 0.5f + 0.5f);
    return lerp(u_ground_color.rgb, u_sky_color.rgb, t);
}

// GGX / Smith-Schlick / Fresnel-Schlick directional key light plus cool outdoor sky ambient & rim (Stage 2D).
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
    // Cool outdoor sky shadow fill + subtle grazing Fresnel sky reflection (Hyperrealism outdoor feel).
    float3 shadow_cool = lerp(float3(0.90f, 0.96f, 1.06f), float3(1.0f, 1.0f, 1.0f), shadow);
    float3 ambient = gpu3d_hemi_ambient(n) * shadow_cool * albedo * (1.0f - 0.5f * metallic);
    float fres_env = pow(1.0f - n_v, 5.0f) * (1.0f - roughness) * (1.0f - roughness);
    float3 env_spec = lerp(u_ground_color.rgb, u_sky_color.rgb * 1.15f, saturate(n.y * 0.5f + 0.5f)) *
                      lerp(f0, float3(1.0f, 1.0f, 1.0f), fres_env) * (0.28f + 0.42f * metallic) *
                      (1.0f - roughness * 0.65f);
    return direct * kPi + ambient + env_spec;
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

// Smooth value noise in [0, 1] and a 3-octave fBm (Stage 2D organic terrain detail).
float gpu3d_noise(float2 p) {
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = gpu3d_hash12(i);
    float b = gpu3d_hash12(i + float2(1.0f, 0.0f));
    float c = gpu3d_hash12(i + float2(0.0f, 1.0f));
    float d = gpu3d_hash12(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// Narrow the interpolation zone between cell centres without shifting straight banks.
float2 gpu3d_shoulders(float2 p) {
    float2 c = floor(p - 0.5f) + 0.5f;
    float r = 0.32f + 0.10f * gpu3d_noise(p * 0.73f);
    return c + smoothstep(0.5f - r, 0.5f + r, p - c);
}

float2 gpu3d_bank(float2 p) {
    float2 warp = float2(gpu3d_noise(p * 0.75f), gpu3d_noise(p * 0.75f + 17.3f)) - 0.5f;
    return gpu3d_shoulders(p + warp * 0.24f);
}

float gpu3d_fbm(float2 p) {
    return gpu3d_noise(p) * 0.55f + gpu3d_noise(p * 2.03f + 7.1f) * 0.30f + gpu3d_noise(p * 4.11f + 3.7f) * 0.15f;
}

// Soft Voronoi / cellular sunlit underwater caustics (Stage 2D): delicate shimmering web in [0, 1], zero harsh lines.
float gpu3d_voronoi_web(float2 p) {
    float2 n = floor(p);
    float2 f = frac(p);
    float md1 = 8.0f;
    float md2 = 8.0f;
    [unroll] for (int j = -1; j <= 1; ++j) {
        [unroll] for (int i = -1; i <= 1; ++i) {
            float2 g = float2(float(i), float(j));
            float h1 = gpu3d_hash12(n + g);
            float h2 = gpu3d_hash12(n + g + 31.7f);
            float2 o = 0.15f + 0.70f * float2(h1, h2);
            float2 r = g + o - f;
            float d = dot(r, r);
            if (d < md1) {
                md2 = md1;
                md1 = d;
            } else if (d < md2) {
                md2 = d;
            }
        }
    }
    float edge = sqrt(md2) - sqrt(md1);
    return 1.0f - smoothstep(0.0f, 0.24f, edge);
}

float gpu3d_caustics(float2 p, float t) {
    float2 q1 = p * 1.35f + float2(t * 0.22f, -t * 0.17f);
    float2 q2 = p * 1.95f + float2(-t * 0.18f, t * 0.24f) + 5.3f;
    float c = gpu3d_voronoi_web(q1) * 0.62f + gpu3d_voronoi_web(q2) * 0.45f;
    return saturate(c * c);
}

// Light clip position -> shadow map UV (top-left origin) and depth.
float3 gpu3d_shadow_coord(float4 light_clip) {
    float3 ndc = light_clip.xyz / max(light_clip.w, 1e-6f);
    return float3(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f, ndc.z);
}

#endif  // ANTS_GPU3D_COMMON_HLSLI
