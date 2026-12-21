// Native heightfield, photo materials, backyard perimeter and volcanic terrain.
#define PHOTO_TERRAIN
#include "gpu3d_shadow.hlsli"
#include "gpu3d_photo.hlsli"

[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
Texture2D<float4> u_height_tex : register(t0, space0);

[[vk::combinedImageSampler]][[vk::binding(0, 0)]]
SamplerState u_height_samp : register(s0, space0);

[[vk::combinedImageSampler]][[vk::binding(1, 0)]]
Texture2D<float4> u_mat_vs_tex : register(t1, space0);

[[vk::combinedImageSampler]][[vk::binding(1, 0)]]
SamplerState u_mat_vs_samp : register(s1, space0);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
Texture2DArray<float4> u_albedo_array : register(t1, space2);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
SamplerState u_albedo_samp : register(s1, space2);

[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
Texture2D<float4> u_mat_tex : register(t2, space2);

[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
SamplerState u_mat_samp : register(s2, space2);

struct TerrainIn {
    [[vk::location(0)]] float2 cell : TEXCOORD0;  // grid corner in [0, cells]
};

struct TerrainOut {
    float4 position    : SV_Position;
    [[vk::location(0)]] float3 world_pos   : TEXCOORD0;
    [[vk::location(1)]] float3 normal      : TEXCOORD1;
    [[vk::location(2)]] float4 light_clip  : TEXCOORD2;
};

float2 terrain_map_size() { return float2(u_cam_right.w, u_cam_up.w); }

// Distance (tiles) outside the playable map, 0 inside.
float terrain_outside_of(float2 xz, float2 map) {
    float2 d = max(max(-xz, xz - map), 0.0f);
    return length(d);
}

float terrain_outside(float2 xz) { return terrain_outside_of(xz, terrain_map_size()); }

// Organic backyard berm past the map edge (mirrored on the CPU by gpu_surround_berm for the surround props).
float terrain_berm(float2 xz, float base_h) {
    float d = terrain_outside(xz);
    float und = 0.10f * sin(xz.x * 0.61f + 1.3f) * sin(xz.y * 0.53f + 0.4f) + 0.06f * sin(xz.x * 1.7f + xz.y * 1.1f);
    if (u_world.y > 0.5f) {
        // Grand Canyon: keep the deep gorge open off north/south while undulating the outer sandstone mesa rims.
        float mesa = smoothstep(1.5f, 3.5f, base_h - u_world.w);
        return (0.30f * smoothstep(0.5f, 5.0f, d) + und * 1.3f * smoothstep(0.0f, 2.0f, d)) * mesa;
    }
    return 0.74f * smoothstep(0.2f, 3.8f, d) + und * 1.8f * smoothstep(0.0f, 2.0f, d);
}

float terrain_base_height(float2 xz) {
    float2 uv = xz / terrain_map_size();
    return u_height_tex.SampleLevel(u_height_samp, uv, 0.0f).r * u_terrain.x;
}

// The four mirrored vents are centred on the 2x2 blocked corner cells of Volcano.
float vent_radius(float2 p, float2 map) {
    float2 q = min(p, map - p) - 2.0f;
    return length(q) * (0.88f + 0.24f * gpu3d_noise(p * 4.5f));
}

// Full visual height: heightfield + surround berm + smooth rounded pond basin sculpting & organic canyon wall relief.
// Dry playable land keeps the exact heightfield so CPU-placed items & ants sit 100% flush.
float terrain_height_at(float2 xz) {
    float2 map = terrain_map_size();
    float outside = terrain_outside(xz);
    float inside_mask = 1.0f - smoothstep(0.0f, 0.8f, outside);
    float h = terrain_base_height(u_world.y > 0.5f ? gpu3d_shoulders(xz) : xz);
    if (u_world.y > 0.5f) {
        if (u_world.y > 1.5f) {
            float r = vent_radius(xz, map);
            h += 1.86f * pow(saturate((1.68f - r) / 1.16f), 1.35f) - 0.53f * (1.0f - smoothstep(0.23f, 0.52f, r));
        }
        float h01 = saturate((h - u_world.w) / 3.912f);
        float wall = 4.0f * h01 * (1.0f - h01);
        h += ((gpu3d_noise(xz * 2.1f + 5.0f) - 0.5f) * 0.95f + (gpu3d_noise(xz * 5.7f) - 0.5f) * 0.28f) * wall;
    } else if (u_world.w > 0.001f) {
        // Smooth rounded pond contour driven by corner-rounded u_mat_vs_tex.a (0.50 = waterline).
        float wet = u_mat_vs_tex.SampleLevel(u_mat_vs_samp, gpu3d_bank(xz) / map, 0.0f).a;
        float basin = smoothstep(0.42f, 0.62f, wet);
        float deep = smoothstep(0.62f, 0.94f, wet);
        float target_y = u_world.w - basin * 0.24f - deep * 0.26f;
        h = lerp(h, target_y, inside_mask * smoothstep(0.32f, 0.46f, wet));
        // On land right outside a rounded corner where the unsmoothed height texel dipped, lift back cleanly to lift.
        h = lerp(h, max(h, u_world.w), inside_mask * (1.0f - smoothstep(0.34f, 0.45f, wet)));
    }
    return h + terrain_berm(xz, h);
}

float3 terrain_world(float2 cell) {
    float m = u_world.x;
    float2 xz = cell / max(u_terrain.y, 1.0f) * (terrain_map_size() + 2.0f * m) - m;
    return float3(xz.x, terrain_height_at(xz), xz.y);
}

TerrainOut vs_terrain(TerrainIn input) {
    TerrainOut o;
    float3 wp = terrain_world(input.cell);
    float2 step_xz = (terrain_map_size() + 2.0f * u_world.x) / max(u_terrain.y, 1.0f);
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

float3 albedo_layer(float2 uv, float layer) {
    // Two scales per layer break up the tiling; a slow macro tone keeps large areas from looking flat.
    float3 a = u_albedo_array.Sample(u_albedo_samp, float3(uv, layer)).rgb;
    float3 b = u_albedo_array.Sample(u_albedo_samp, float3(uv * 0.29f + 0.37f, layer)).rgb;
    return lerp(a, b, 0.35f);
}

// Grand Canyon sandstone strata (port of the OpenGL canyon_3d.inc rock material, in render space).
float3 canyon_strata(float3 wp, float lift) {
    float y = wp.y - lift;
    float2 rock = float2(wp.x + 0.71f * wp.z, y);
    float chips = gpu3d_noise(rock * float2(7.0f, 3.0f)) + gpu3d_noise(rock * 21.0f) * 0.31f;
    float yy = y + 0.13f * gpu3d_noise(rock * 1.4f) + 0.054f * chips;
    float seam = frac(6.0f * yy);
    float bed = gpu3d_noise(float2(yy * 4.0f, 2.0f)) * 0.63f + 0.37f * gpu3d_hash12(float2(floor(yy * 6.0f), 2.0f));
    float crack = smoothstep(0.14f, 0.32f, gpu3d_noise(rock * float2(3.0f, 0.56f) + chips * 0.34f));
    float3 c = lerp(float3(0.18f, 0.038f, 0.020f), float3(0.84f, 0.32f, 0.095f), bed);
    c *= (0.58f + 0.42f * smoothstep(0.0f, 0.24f, seam)) * (0.55f + 0.45f * crack) * (0.60f + 0.46f * chips);
    return c * lerp(0.28f, 1.0f, smoothstep(0.0f, 3.4f, y));
}

float4 ps_terrain(TerrainOut input) : SV_Target0 {
    float3 wp = input.world_pos;
    float2 xz = wp.xz;
    float2 map = float2(max(u_scene_fs.z, 1.0f), max(u_scene_fs.w, 1.0f));
    float lift = u_ground_color.w;
    float t = u_scene_fs.y;
    bool canyon = u_world_fs.y > 0.5f;

    // Domain-warped material lookup: rounded, noise-feathered boundaries instead of straight tile seams.
    float2 warp = gpu3d_bank(xz) - xz;
    float4 mat = u_mat_tex.Sample(u_mat_samp, (xz + warp) / map);
    // One mineral surface right up to the geometric cliff break.
    if (canyon && u_world_fs.y < 1.5f) mat = float4(1, 0, 0, 0);
    float edge_n = gpu3d_noise(xz * 6.5f) - 0.5f;
    float w_sand = smoothstep(0.28f, 0.72f, mat.r + edge_n * 0.28f);
    float w_mud = smoothstep(0.30f, 0.70f, mat.g + edge_n * 0.28f);
    float w_slate = smoothstep(0.32f, 0.68f, mat.b + edge_n * 0.22f);
    float wet = saturate(mat.a + edge_n * 0.08f);
    if (u_world_fs.w < 0.5f) {
        w_sand = max(w_sand, saturate((u_eye_pos.w + 0.12f - wp.y) * 6.0f));
    }

    // Micro relief: noise-gradient bump on top of the heightfield normal.
    float2 bp = xz * 5.0f;
    float b0 = gpu3d_noise(bp);
    float bx = gpu3d_noise(bp + float2(0.12f, 0.0f));
    float bz = gpu3d_noise(bp + float2(0.0f, 0.12f));
    float3 n = normalize(normalize(input.normal) + float3(b0 - bx, 0.0f, b0 - bz) * 2.0f);
    float3 v = normalize(u_eye_pos.xyz - wp);
    float slope = 1.0f - saturate(normalize(input.normal).y);

    float2 tuv = xz * 0.5f;
    float3 grass = albedo_layer(tuv, 0.0f);
    float3 dirt  = albedo_layer(tuv, 1.0f);
    float3 rock  = albedo_layer(tuv * 0.7f, 2.0f);
    float3 sand  = albedo_layer(tuv, 3.0f);
    float3 mud   = albedo_layer(tuv * 0.8f, 4.0f);
    float3 slate = albedo_layer(tuv * 0.5f, 5.0f);
    float3 moss  = albedo_layer(tuv * 0.9f, 7.0f);

    // Lush grass / bare-soil patchwork with a slow macro tone and gradual sandy shoreline (#388 parity).
    float patch = gpu3d_fbm(xz * 0.33f);
    float w_dirt = smoothstep(0.50f, 0.70f, patch + edge_n * 0.12f);
    float w_shore_sand = smoothstep(0.14f, 0.48f, wet) * u_world_fs.w;
    float3 albedo = lerp(grass, dirt, w_dirt * 0.85f);
    albedo = lerp(albedo, moss, smoothstep(0.32f, 0.10f, patch) * 0.45f);
    albedo = lerp(albedo, sand, max(w_sand, w_shore_sand * 0.76f));
    albedo = lerp(albedo, mud, w_mud);
    albedo = lerp(albedo, slate, w_slate);
    float roughness = lerp(lerp(0.88f, 0.94f, w_dirt), 0.64f, w_slate);
    roughness = lerp(roughness, 0.40f, w_mud);
    albedo *= 0.86f + 0.28f * gpu3d_fbm(xz * 0.11f + 3.0f);

    // Steep slopes: weathered rock, or banded sandstone walls and dusty mesas on the Grand Canyon.
    float w_rock = smoothstep(0.28f, 0.52f, slope);
    float river_spec = 0.0f;
    if (canyon) {
        float y = wp.y - lift;
        float3 mesa_base = lerp(albedo_layer(tuv, 6.0f), dirt, 0.25f) * (0.86f + 0.28f * gpu3d_noise(xz * 1.7f));
        float3 mesa = lerp(mesa_base, sand * float3(1.04f, 0.92f, 0.78f), w_sand * 0.72f);
        mesa = lerp(mesa, slate * float3(0.96f, 0.92f, 0.86f), w_slate * 0.82f);
        mesa = lerp(mesa, mud, w_mud * 0.85f);
        float3 floor_c = lerp(float3(0.095f, 0.077f, 0.086f), float3(0.255f, 0.183f, 0.144f), gpu3d_fbm(xz * 3.0f));
        // Meandering sunlit river channel along the gorge floor (OpenGL canyon_3d.inc parity).
        float silt = gpu3d_noise(xz * 3.0f) + 0.35f * gpu3d_noise(xz * 13.0f);
        float d = abs(xz.x - map.x * 0.5f - 1.52f * sin(0.53f * xz.y) - 0.58f * sin(xz.y * 1.18f) - 0.46f * silt);
        float w_river = (1.0f - smoothstep(0.67f, 0.92f, d)) * (1.0f - smoothstep(0.4f, 1.4f, y));
        float rip = 0.78f + 0.34f * gpu3d_noise(xz * float2(9.0f, 38.0f) + float2(0.0f, -t * 1.8f));
        float3 river = float3(0.055f, 0.242f, 0.276f) * rip;
        float foam_r = (1.0f - smoothstep(0.0f, 0.11f, abs(d - 0.78f))) * silt * (1.0f - smoothstep(0.4f, 1.4f, y));
        floor_c = lerp(floor_c, river, w_river) + float3(0.18f, 0.24f, 0.24f) * foam_r;
        floor_c *= 0.68f + 0.32f * smoothstep(0.0f, 4.2f, 6.0f - abs(xz.x - map.x * 0.5f));
        float3 ground = lerp(floor_c, mesa, smoothstep(2.4f, 3.65f, y));
        albedo = lerp(ground, canyon_strata(wp, lift), smoothstep(0.20f, 0.44f, slope));
        roughness = lerp(0.86f, 0.14f, w_river);
        river_spec = w_river;
        w_rock = 0.0f;
    }
    albedo = lerp(albedo, rock, w_rock);
    roughness = lerp(roughness, 0.80f, w_rock);

    // Organic outer surround past the map edge (deep backyard mossy earth or warm canyon sandstone mesa).
    float outside = terrain_outside_of(xz, map);
    if (outside > 0.0f) {
        float litter = gpu3d_fbm(xz * 0.9f + 2.0f);
        if (canyon) {
            float3 rim_out = lerp(albedo_layer(tuv, 6.0f), canyon_strata(wp, lift), 0.32f);
            albedo = lerp(albedo, rim_out, smoothstep(0.0f, 1.4f, outside));
            albedo *= lerp(1.0f, 0.52f, smoothstep(3.5f, 11.5f, outside));
        } else {
            float3 apron = lerp(lerp(sand, rock, 0.35f), moss, smoothstep(0.6f, 2.4f, outside + litter));
            apron = lerp(apron, dirt * float3(0.78f, 0.68f, 0.52f), smoothstep(0.52f, 0.74f, litter) * 0.62f);
            albedo = lerp(albedo, apron, smoothstep(0.0f, 1.1f, outside));
            albedo *= lerp(1.0f, 0.48f, smoothstep(3.5f, 11.5f, outside));
        }
    }

    // Gradual wet bank towards the water: darker, glossier, silty (#388 parity), fading cleanly into the dry berm.
    float in_map = 1.0f - smoothstep(0.0f, 1.0f, outside);
    float wet_bank = smoothstep(0.08f, 0.52f, wet) * u_world_fs.w * in_map * (canyon ? 0.0f : 1.0f);
    albedo = lerp(albedo, albedo * float3(0.50f, 0.47f, 0.42f), saturate(wet_bank * 0.95f));
    roughness = lerp(roughness, 0.26f, saturate(wet_bank));

    // Physical scale and channels match the garden plates (R roughness, G height, B trough).
    float2 dry = xz * 0.25f;
    float grain = gpu3d_noise(xz * 24.0f);
    float pores = gpu3d_noise(xz * 53.0f);
    float grit = (grain - 0.5f) * 0.38f + (pores - 0.5f) * 0.24f;
    if (u_environment.x > 0.5f) {
        float height = surfaces.Sample(surfaces_s, float3(dry, 0)).g;
        dry += (height - 0.5f) * v.xz * 0.028f;
        float3 soilUV = float3(dry, 0);
        float3 mudUV = float3(xz * 0.2755f, 1);
        float3 grassUV = float3(xz * 0.21f, 2);
        // Crossfade a rotated secondary patch across low-frequency soil regions.
        float3 rotated = float3(-dry.y * 0.74f + 0.23f, dry.x * 0.74f, 0);
        float blend = smoothstep(0.26f, 0.72f, gpu3d_noise(xz * 0.42f));
        float3 mineral = lerp(plates.Sample(plates_s, soilUV).rgb, plates.Sample(plates_s, rotated).rgb, blend);
        float3 humus = plates.Sample(plates_s, mudUV).rgb;
        float3 blades = plates.Sample(plates_s, grassUV).rgb;
        float3 srh = lerp(surfaces.Sample(surfaces_s, soilUV).rgb, surfaces.Sample(surfaces_s, rotated).rgb, blend);
        float3 mrh = surfaces.Sample(surfaces_s, mudUV).rgb;
        float damp = smoothstep(0.22f, 0.74f, max(w_mud, wet_bank * 0.84f) + 0.14f * (mrh.g - srh.g));
        float cover = smoothstep(0.56f, 0.75f, patch + grit * 0.22f) * 0.38f;
        cover = max(cover, smoothstep(0.42f, 2.2f, outside) * 0.83f);
        float3 soil = mineral * float3(0.86f, 0.78f, 0.68f) * (0.6f + 0.72f * patch);
        soil = lerp(soil, blades * float3(0.86f, 2.42f, 1.38f), cover);
        soil = lerp(soil, mineral * 1.25f, w_sand);
        soil = lerp(soil, lerp(humus, mineral * 0.44f, 0.56f) * (1.06f - 0.42f * mrh.b), damp);
        float3 rotatedN = normals.Sample(normals_s, rotated).xyz;
        rotatedN.xy = float2(1.0f - rotatedN.y, rotatedN.x);
        float3 ntex = lerp(normals.Sample(normals_s, soilUV).xyz, rotatedN, blend);
        ntex = lerp(ntex, normals.Sample(normals_s, grassUV).xyz, cover);
        ntex = lerp(ntex, normals.Sample(normals_s, mudUV).xyz, damp) * 2.0f - 1.0f;
        float3 detail = float3(ntex.x, 0, -ntex.y);
        n = normalize(n + (detail - n * dot(n, detail)) * 1.12f);
        float rough = lerp(srh.r, surfaces.Sample(surfaces_s, grassUV).r, cover);
        rough = lerp(rough, mrh.r * (0.92f - 0.35f * mrh.b), damp);
        roughness = lerp(roughness, clamp(rough, 0.21f, 0.94f), 0.86f * (1.0f - river_spec));
        sand = mineral;
        mud = humus;
        if (canyon) {
            float mesa = smoothstep(3.1f, 3.89f, wp.y - lift);
            float3 silt = lerp(soil, mineral * float3(1.85f, 1.92f, 2.0f), w_sand);
            albedo = lerp(albedo, silt, mesa * 0.86f);
            float moss = smoothstep(0.0f, 1.3f, outside) * mesa;
            albedo = lerp(albedo, blades * float3(0.82f, 1.92f, 0.94f), moss);
            albedo *= lerp(1.0f, 0.51f + 2.18f * mineral, 0.86f * (1.0f - river_spec));
        } else {
            albedo = lerp(soil, rock * (0.55f + mineral * 2.5f), w_rock);
            albedo *= 1.0f - smoothstep(1.0f, 9.0f, outside) * 0.68f;
        }
    }
    // Staggered split flagstones with dark dirt in the joints.
    float2 paving = xz + 0.042f * edge_n;
    paving.x += 0.5f * (floor(paving.y) % 2.0f);
    float2 joint = abs(frac(paving) - 0.5f);
    float face = 1.0f - smoothstep(0.436f, 0.5f, max(joint.x, joint.y));
    float stone = 0.68f + 0.4f * gpu3d_hash12(floor(paving)) + grit;
    albedo = lerp(albedo, slate * stone * (0.26f + 0.74f * face), w_slate * in_map);
    // Small embedded stones with an occluded lip, fading below the pixel footprint.
    float2 pebble = xz * 6.0f;
    float2 pc = floor(pebble);
    float pick = gpu3d_hash12(pc);
    float2 local = frac(pebble) - 0.5f + 0.38f * (float2(gpu3d_hash12(pc + 4), gpu3d_hash12(pc + 9)) - 0.5f);
    float peb = length(local * float2(1.0f, 1.34f));
    float amount = smoothstep(0.78f, 0.94f, pick) * (1.0f - smoothstep(0.28f, 0.68f, fwidth(pebble.x)));
    amount *= (1.0f - w_slate) * (1.0f - river_spec);
    float lip = 1.0f - smoothstep(0.19f, 0.33f, peb);
    float cap = 1.0f - smoothstep(0.13f, 0.22f, peb);
    albedo *= (1.0f + grit) * (1.0f - amount * lip * 0.56f);
    albedo = lerp(albedo, rock * (0.48f + pick * 0.68f), amount * cap);
    n = normalize(n + float3(local.x, 0, local.y) * (amount * cap * 4.0f));

    float3 emission = 0.0f;
    if (u_world_fs.y > 1.5f) {
        float y = wp.y - lift;
        float r = vent_radius(xz, map);
        float2 q = xz + 0.23f * gpu3d_fbm(xz * 1.9f + t * 0.08f);
        float crack = abs(gpu3d_noise(q * 1.6f) - 0.5f);
        float fissure = 1.0f - smoothstep(0.012f, 0.068f, crack);
        float melt = 1.0f - smoothstep(0.15f, 0.87f, y);
        float crater = 1.0f - smoothstep(0.30f, 0.52f, r);
        float flow = gpu3d_fbm(q * 2.7f + float2(t * 0.16f, -t * 0.31f));
        // Convecting crust. Narrow white-hot seams sit inside a broader orange edge glow.
        float2 drift = float2(0.35f * sin(t * 0.05f + q.y * 0.11f), t * 0.045f);
        float seam = gpu3d_voronoi_web(q * 0.46f + drift);
        float heat = saturate(melt * (0.06f + smoothstep(0.71f, 0.99f, seam) + 0.18f * fissure
                            + smoothstep(0.65f, 0.88f, flow)) + crater);
        heat += fissure * (0.20f * slope + 0.36f * smoothstep(4.1f, 5.6f, y));
        float3 basalt = (0.13f + 0.13f * flow) * float3(1.0f, 0.92f, 0.87f) * clamp(0.65f + sand * 1.65f, 0.65f, 1.45f);
        float3 ash = 0.06f + albedo * float3(0.55f, 0.48f, 0.43f);
        basalt = lerp(basalt, ash, smoothstep(0.0f, 2.0f, outside));
        albedo = basalt * (1.0f + grit) * (1.0f - 0.42f * fissure) * (1.0f - 0.65f * melt);
        albedo *= 0.65f + 0.66f * gpu3d_noise(xz * 0.72f);
        emission = float3(3.4f, 0.18f, 0.002f) * heat * heat + float3(3.0f, 1.12f, 0.035f) * pow(heat, 5.0f);
        emission += float3(0.34f, 0.039f, 0.004f) * (seam * seam + 0.13f) * exp(-max(0.0f, y) * 0.72f);
        roughness = lerp(roughness, 0.56f + 0.24f * flow, 0.55f);
        river_spec = 0.0f;
    }
    float n_l = dot(n, normalize(u_key_dir.xyz));
    float shadow = gpu3d_shadow(input.light_clip, n_l);

    // Pond bed: warm pebbled/silty bed under crystal-clear aqua pond water with subtle Voronoi sunlit caustics.
    float depth = u_world_fs.z - wp.y;
    float under = step(0.0f, depth) * step(0.42f, wet) * step(0.5f, in_map) * (canyon ? 0.0f : 1.0f);
    float3 color;
    if (under > 0.5f) {
        float d01 = saturate(depth / 0.45f);
        float3 bed_mat = lerp(sand * 0.75f, lerp(mud, rock, 0.45f) * 0.68f, d01 * 0.65f);
        float3 aqua = lerp(float3(0.41f, 0.76f, 0.86f), float3(0.065f, 0.33f, 0.60f), d01);
        albedo = bed_mat * aqua;
        float caust = gpu3d_caustics(xz, t) * exp(-depth * 1.1f) * 0.42f * u_world_fs.w;
        color = gpu3d_shade(albedo, n, v, 0.0f, 0.76f, shadow) +
                float3(0.28f, 0.62f, 0.58f) * caust * shadow * u_key_color.rgb * 0.35f;
    } else {
        color = gpu3d_shade(albedo, n, v, 0.0f, roughness, shadow);
        if (river_spec > 0.01f) {
            float3 rn = normalize(float3((gpu3d_noise(xz * 8.0f + t * 0.7f) - 0.5f) * 0.25f, 1.0f,
                                         (gpu3d_noise(xz * 8.0f - t * 0.6f + 4.0f) - 0.5f) * 0.25f));
            float3 rr = reflect(-v, rn);
            float rspec = pow(saturate(dot(rr, normalize(u_key_dir.xyz))), 96.0f) * 2.2f * shadow * river_spec;
            color += u_key_color.rgb * rspec;
        }
    }
    if (u_environment.x > 0.5f) color += garden_ibl(n, v, roughness, albedo);
    color += emission;
    float haze = smoothstep(7.5f, 11.95f, outside);
    color = lerp(color, u_fog_color.rgb, max(smoothstep(11.0f, 11.96f, outside),
                                           haze * smoothstep(0.78f, 0.96f, u_environment.y)));
    return float4(gpu3d_apply_fog(color, wp), 1.0f);
}
