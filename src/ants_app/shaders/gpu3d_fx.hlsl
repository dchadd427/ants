// Stage 2B water and 3D VFX passes (all instanced, drawn after opaque geometry with depth test on and
// depth writes off): animated water rects, camera-facing billboards (smoke, fire, sparks), ground
// discs (selection rings, auras, scorch marks) and lightning beams.
// Entry points: vs_water/ps_water, vs_billboard/ps_billboard, vs_disc/ps_disc, vs_beam/ps_beam.

#include "gpu3d_shadow.hlsli"

// ---------------------------------------------------------------------------------------------
// Water
// ---------------------------------------------------------------------------------------------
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
    // Sum of four directional sine waves -> analytic surface gradient.
    float2 g = float2(0.0f, 0.0f);
    g += float2(0.83f, 0.56f) * cos(dot(p, float2(0.83f, 0.56f)) * 3.1f + t * 1.7f) * 3.1f;
    g += float2(-0.42f, 0.91f) * cos(dot(p, float2(-0.42f, 0.91f)) * 4.7f + t * 2.3f) * 4.7f * 0.6f;
    g += float2(0.97f, -0.24f) * cos(dot(p, float2(0.97f, -0.24f)) * 7.9f + t * 3.1f) * 7.9f * 0.3f;
    g += float2(-0.66f, -0.75f) * cos(dot(p, float2(-0.66f, -0.75f)) * 11.3f + t * 4.2f) * 11.3f * 0.15f;
    float3 n = normalize(float3(-g.x * amp, 1.0f, -g.y * amp));
    float3 v = normalize(u_eye_pos.xyz - input.world_pos);
    float3 l = normalize(u_key_dir.xyz);
    float fresnel = 0.02f + 0.98f * pow(1.0f - saturate(dot(n, v)), 5.0f);
    float3 r = reflect(-v, n);
    float3 sky = lerp(u_ground_color.rgb, u_sky_color.rgb * 1.15f, saturate(r.y * 0.5f + 0.5f));
    float3 deep = float3(0.035f, 0.11f, 0.13f);
    float shadow = gpu3d_shadow(input.light_clip, dot(n, l));
    float spec = pow(saturate(dot(r, l)), 180.0f) * 6.0f * shadow;
    float3 color = lerp(deep * (0.55f + 0.45f * shadow), sky, fresnel) + u_key_color.rgb * spec;
    float alpha = saturate(input.params.y + fresnel * 0.35f);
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
