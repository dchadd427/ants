// Stage 2B water and 3D VFX passes (all instanced, drawn after opaque geometry with depth test on and
// depth writes off): animated water rects, camera-facing billboards (smoke, fire, sparks), ground
// discs (selection rings, auras, scorch marks) and lightning beams.
// Entry points: vs_water/ps_water, vs_billboard/ps_billboard, vs_disc/ps_disc, vs_beam/ps_beam.

#include "gpu3d_shadow.hlsli"

// ---------------------------------------------------------------------------------------------
// Water
// ---------------------------------------------------------------------------------------------
[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
Texture2D<float4> u_bed_tex : register(t1, space2);

[[vk::combinedImageSampler]][[vk::binding(1, 2)]]
SamplerState u_bed_samp : register(s1, space2);

[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
Texture2D<float4> u_water_mat_tex : register(t2, space2);

[[vk::combinedImageSampler]][[vk::binding(2, 2)]]
SamplerState u_water_mat_samp : register(s2, space2);

struct WaterIn {
    [[vk::location(0)]] float2 corner : TEXCOORD0;  // [0, 1]^2
    [[vk::location(1)]] float4 rect   : TEXCOORD1;  // x0, z0, width, depth (tiles)
    [[vk::location(2)]] float4 params : TEXCOORD2;  // x = surface height, y = wave amplitude, z = opacity, w = unused
};

struct WaterOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float3 world_pos  : TEXCOORD0;
    [[vk::location(1)]] float4 light_clip : TEXCOORD1;
    [[vk::location(2)]] float2 params     : TEXCOORD2;
};

WaterOut vs_water(WaterIn input) {
    WaterOut o;
    float3 wp = float3(input.rect.x + input.corner.x * input.rect.z, input.params.x,
                       input.rect.y + input.corner.y * input.rect.w);
    o.world_pos = wp;
    o.params = input.params.yz;
    o.light_clip = mul(u_light_view_proj, float4(wp, 1.0f));
    o.position = mul(u_view_proj, float4(wp, 1.0f));
    return o;
}

float4 ps_water(WaterOut input) : SV_Target0 {
    float t = u_scene_fs.y;
    float2 p = input.world_pos.xz;
    float amp = input.params.x;
    // Sum of four directional sine waves plus two drifting noise ripple layers -> analytic-ish surface gradient.
    float2 g = float2(0.0f, 0.0f);
    g += float2(0.83f, 0.56f) * cos(dot(p, float2(0.83f, 0.56f)) * 3.1f + t * 1.7f) * 3.1f;
    g += float2(-0.42f, 0.91f) * cos(dot(p, float2(-0.42f, 0.91f)) * 4.7f + t * 2.3f) * 4.7f * 0.6f;
    g += float2(0.97f, -0.24f) * cos(dot(p, float2(0.97f, -0.24f)) * 7.9f + t * 3.1f) * 7.9f * 0.3f;
    g += float2(-0.66f, -0.75f) * cos(dot(p, float2(-0.66f, -0.75f)) * 11.3f + t * 4.2f) * 11.3f * 0.15f;
    float2 rp = p * 6.0f + float2(t * 0.35f, -t * 0.27f);
    float r0 = gpu3d_noise(rp);
    g += float2(gpu3d_noise(rp + float2(0.15f, 0.0f)) - r0, gpu3d_noise(rp + float2(0.0f, 0.15f)) - r0) * 26.0f;
    float3 n = normalize(float3(-g.x * amp, 1.0f, -g.y * amp));
    float3 v = normalize(u_eye_pos.xyz - input.world_pos);
    float3 l = normalize(u_key_dir.xyz);
    float fresnel = 0.02f + 0.98f * pow(1.0f - saturate(dot(n, v)), 5.0f);
    float3 r = reflect(-v, n);
    float3 sky = lerp(u_ground_color.rgb, u_sky_color.rgb * 1.15f, saturate(r.y * 0.5f + 0.5f));
    float shadow = gpu3d_shadow(input.light_clip, dot(n, l));
    float spec = pow(saturate(dot(r, l)), 180.0f) * 6.0f * shadow;

    // Water depth over the rounded organic terrain bed (#388/#406/#417 parity):
    // When hyper_fx is active (live gameplay), the single water sheet conforms seamlessly to the domain-warped
    // rounded shoreline contour in u_water_mat_tex.a, with crystal-clear pond transparency (alpha 0.10..0.20),
    // crisp sunlit aqua tint, subtle Voronoi shimmer, and a delicate organic shoreline meniscus.
    float2 map = float2(max(u_scene_fs.z, 1.0f), max(u_scene_fs.w, 1.0f));
    float mat_w = u_water_mat_tex.SampleLevel(u_water_mat_samp, gpu3d_bank(p) / map, 0.0f).a;
    float depth;
    float shore_feather = 1.0f;
    if (u_world_fs.w > 0.5f) {
        if (mat_w < 0.44f) discard;
        shore_feather = smoothstep(0.44f, 0.54f, mat_w);
        float basin = smoothstep(0.42f, 0.62f, mat_w);
        float deep = smoothstep(0.62f, 0.94f, mat_w);
        float bed_y = u_ground_color.w - basin * 0.24f - deep * 0.26f;
        depth = max(input.world_pos.y - bed_y, 0.0f);
    } else {
        float bed = u_bed_tex.SampleLevel(u_bed_samp, p / map, 0.0f).r * u_scene_fs.x;
        depth = max(input.world_pos.y - bed, 0.0f);
    }
    float d01 = saturate(depth / 0.45f);
    float3 tint = lerp(float3(0.20f, 0.72f, 0.70f), float3(0.035f, 0.28f, 0.36f), d01);
    float caust = gpu3d_caustics(p, t) * 0.14f * shadow * (1.0f - d01 * 0.35f) * u_world_fs.w;
    float3 body = tint * (u_key_color.rgb * (0.22f + 0.26f * shadow) + u_sky_color.rgb * 0.50f) +
                  float3(0.32f, 0.78f, 0.76f) * caust;
    float3 color = lerp(body, sky, fresnel * 0.85f) + u_key_color.rgb * spec;
    float foam_n = gpu3d_noise(p * 7.0f + float2(t * 0.4f, t * 0.3f));
    float foam = (1.0f - smoothstep(0.0f, 0.055f, depth + (foam_n - 0.5f) * 0.03f)) * (0.45f + 0.55f * foam_n) *
                 shore_feather * u_world_fs.w;
    color = lerp(color, (u_key_color.rgb * shadow + u_sky_color.rgb) * 0.72f, foam * 0.48f);
    float deep_a = clamp(input.params.y, 0.10f, 0.90f);
    float shallow_a = min(0.10f, deep_a);
    float base_alpha = lerp(shallow_a, deep_a, d01);
    float shadow_alpha = (1.0f - shadow) * u_key_dir.w * 0.24f;
    float refl_alpha = clamp(fresnel * 0.95f, 0.0f, 0.45f);
    float spec_alpha = clamp(spec * 0.34f, 0.0f, 0.30f);
    float alpha = clamp(max(base_alpha + shadow_alpha, refl_alpha) + spec_alpha + foam * 0.32f, 0.0f, 0.88f);
    alpha *= smoothstep(0.0f, 0.015f, depth) * shore_feather;
    return float4(gpu3d_apply_fog(color, input.world_pos), alpha);
}

// ---------------------------------------------------------------------------------------------
// Billboards: kind 0 = smoke puff (alpha), 1 = flame (additive), 2 = spark (additive)
// ---------------------------------------------------------------------------------------------
struct BillboardIn {
    [[vk::location(0)]] float2 corner   : TEXCOORD0;  // [-1, 1]^2
    [[vk::location(1)]] float4 pos_size : TEXCOORD1;  // xyz = centre, w = half size (tiles)
    [[vk::location(2)]] float4 color    : TEXCOORD2;  // rgba (linear)
    [[vk::location(3)]] float4 anim     : TEXCOORD3;  // x = age [0, 1], y = kind, z = spin (radians), w = seed
};

struct BillboardOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 corner    : TEXCOORD0;
    [[vk::location(1)]] float4 color     : TEXCOORD1;
    [[vk::location(2)]] float4 anim      : TEXCOORD2;
    [[vk::location(3)]] float3 world_pos : TEXCOORD3;
};

BillboardOut vs_billboard(BillboardIn input) {
    BillboardOut o;
    float c = cos(input.anim.z);
    float s = sin(input.anim.z);
    float2 rc = float2(c * input.corner.x - s * input.corner.y, s * input.corner.x + c * input.corner.y);
    float3 wp = input.pos_size.xyz + (u_cam_right.xyz * rc.x + u_cam_up.xyz * rc.y) * input.pos_size.w;
    o.corner = input.corner;
    o.color = input.color;
    o.anim = input.anim;
    o.world_pos = wp;
    o.position = mul(u_view_proj, float4(wp, 1.0f));
    return o;
}

float4 ps_billboard(BillboardOut input) : SV_Target0 {
    float2 q = input.corner;
    float r = length(q);
    float age = saturate(input.anim.x);
    float kind = input.anim.y;
    float a;
    float3 rgb = input.color.rgb;
    if (kind < 0.5f) {
        float n = gpu3d_hash12(floor((q + input.anim.w) * 6.0f)) * 0.25f;
        a = saturate(1.0f - r - n * r) * (1.0f - age);
        a = a * a;
    } else if (kind < 1.5f) {
        // Teardrop flame: narrower towards the top, white-hot core fading through orange to red.
        float w = lerp(1.0f, 0.25f, saturate(q.y * 0.5f + 0.5f));
        float d = length(float2(q.x / w, q.y * 0.8f + 0.15f));
        float core = saturate(1.0f - d * 1.6f);
        a = saturate(1.0f - d) * (1.0f - age * age);
        rgb = lerp(rgb, float3(1.0f, 0.95f, 0.8f), core) * (1.0f + 2.0f * core);
    } else {
        a = pow(saturate(1.0f - r), 6.0f) * (1.0f - age);
        rgb *= 3.0f;
    }
    a *= input.color.a;
    return float4(gpu3d_apply_fog(rgb, input.world_pos), a);
}

// ---------------------------------------------------------------------------------------------
// Ground discs: kind 0 = ring (dashed when spin != 0), 1 = soft filled aura
// ---------------------------------------------------------------------------------------------
struct DiscIn {
    [[vk::location(0)]] float2 corner     : TEXCOORD0;  // [-1, 1]^2
    [[vk::location(1)]] float4 pos_radius : TEXCOORD1;  // xyz = centre (y = ground height), w = radius
    [[vk::location(2)]] float4 color      : TEXCOORD2;
    [[vk::location(3)]] float4 params     : TEXCOORD3;  // x = ring thickness (fraction of radius), y = spin, z = kind, w = dash count
};

struct DiscOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 corner    : TEXCOORD0;
    [[vk::location(1)]] float4 color     : TEXCOORD1;
    [[vk::location(2)]] float4 params    : TEXCOORD2;
    [[vk::location(3)]] float3 world_pos : TEXCOORD3;
};

DiscOut vs_disc(DiscIn input) {
    DiscOut o;
    float3 wp = input.pos_radius.xyz + float3(input.corner.x, 0.0f, input.corner.y) * input.pos_radius.w;
    wp.y += 0.02f;
    o.corner = input.corner;
    o.color = input.color;
    o.params = input.params;
    o.world_pos = wp;
    o.position = mul(u_view_proj, float4(wp, 1.0f));
    return o;
}

float4 ps_disc(DiscOut input) : SV_Target0 {
    float r = length(input.corner);
    float a;
    if (input.params.z > 1.5f) {
        float2 p = input.world_pos.xz;
        float t = input.params.y;
        float d = lerp(max(abs(input.corner.x), abs(input.corner.y)), r, 0.28f);
        float boil = gpu3d_fbm(p * 3.2f + 0.35f * sin(t + p.yx));
        float bubble = length(frac(p * 2.7f) - 0.5f);
        float phase = frac(t * 0.78f + gpu3d_hash12(floor(p * 2.7f)));
        float rim = (1.0f - smoothstep(0.02f, 0.065f, abs(bubble - phase * 0.36f))) * (1.0f - phase);
        float heat = saturate(boil + rim - 0.2f * d);
        float3 lava = float3(5.6f, 0.48f, 0.008f) * heat + float3(3, 2, 0.12f) * pow(heat, 4.0f);
        return float4(lava, input.color.a * (1.0f - smoothstep(0.89f, 1.03f, d + 0.12f * (boil - 0.5f))));
    }
    if (input.params.z < 0.5f) {
        float th = max(input.params.x, 0.01f);
        float edge = fwidth(r) * 1.5f;
        a = smoothstep(1.0f - th - edge, 1.0f - th, r) * (1.0f - smoothstep(1.0f - edge, 1.0f, r));
        if (input.params.w > 0.5f) {
            float ang = atan2(input.corner.y, input.corner.x) + input.params.y;
            float dash = frac(ang / (2.0f * kPi) * input.params.w);
            a *= step(0.35f, dash);
        }
    } else {
        a = saturate(1.0f - r);
        a = a * a;
    }
    return float4(input.color.rgb, input.color.a * a);
}

// ---------------------------------------------------------------------------------------------
// Lightning beams: camera-facing ribbon with per-segment jitter, additive
// ---------------------------------------------------------------------------------------------
struct BeamIn {
    [[vk::location(0)]] float2 corner      : TEXCOORD0;  // x = t along the beam [0, 1], y = side [-1, 1]
    [[vk::location(1)]] float4 start_width : TEXCOORD1;  // xyz = start, w = half width
    [[vk::location(2)]] float4 end_seed    : TEXCOORD2;  // xyz = end, w = seed
    [[vk::location(3)]] float4 color       : TEXCOORD3;  // rgb = glow color, a = intensity
};

struct BeamOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float  side  : TEXCOORD0;
    [[vk::location(1)]] float4 color : TEXCOORD1;
};

BeamOut vs_beam(BeamIn input) {
    BeamOut o;
    float3 a = input.start_width.xyz;
    float3 b = input.end_seed.xyz;
    float t = input.corner.x;
    float3 axis = b - a;
    float3 view = normalize(u_eye_time.xyz - lerp(a, b, 0.5f));
    float3 side = cross(axis, view);
    float side_len = length(side);
    side = side_len > 1e-5f ? side / side_len : u_cam_right.xyz;
    float3 up2 = normalize(cross(view, side));
    float seg = floor(t * 16.0f + 0.5f);
    float flicker = floor(u_eye_time.w * 24.0f);
    float j1 = gpu3d_hash12(float2(seg, input.end_seed.w + flicker)) - 0.5f;
    float j2 = gpu3d_hash12(float2(seg + 17.0f, input.end_seed.w - flicker)) - 0.5f;
    float envelope = sin(saturate(t) * kPi);
    float3 jitter = (side * j1 + up2 * j2) * length(axis) * 0.08f * envelope;
    float3 wp = a + axis * t + jitter + side * input.corner.y * input.start_width.w;
    o.side = input.corner.y;
    o.color = input.color;
    o.position = mul(u_view_proj, float4(wp, 1.0f));
    return o;
}

float4 ps_beam(BeamOut input) : SV_Target0 {
    float d = abs(input.side);
    float core = exp(-d * d * 28.0f);
    float glow = exp(-d * d * 4.0f) * 0.45f;
    float3 rgb = lerp(input.color.rgb, float3(1.0f, 1.0f, 1.0f), core) * (core * 3.0f + glow);
    return float4(rgb * input.color.a, 1.0f);
}
