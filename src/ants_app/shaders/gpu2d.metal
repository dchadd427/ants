// Metal Shading Language source for SdlGpu2dBackend (Epic #339 Stage 2).
// Matches src/ants_app/shaders/gpu2d.hlsl and SDL3/SDL_gpu.h MSL binding conventions.

#include <metal_stdlib>
using namespace metal;

struct VSInput {
    float2 pos   [[attribute(0)]];
    float2 uv    [[attribute(1)]];
    float4 color [[attribute(2)]];
};

struct VSOutput {
    float4 position [[position]];
    float2 uv;
    float4 color;
};

struct Gpu2dUniforms {
    float2 u_proj_size;
    float  u_flip_y;
    float  u_pad;
};

vertex VSOutput vs_main(VSInput in [[stage_in]],
                        constant Gpu2dUniforms& u [[buffer(0)]]) {
    VSOutput out_v;
    float nx = (in.pos.x / u.u_proj_size.x) * 2.0f - 1.0f;
    float ny = u.u_flip_y * (1.0f - (in.pos.y / u.u_proj_size.y) * 2.0f);
    out_v.position = float4(nx, ny, 0.0f, 1.0f);
    out_v.uv = in.uv;
    out_v.color = in.color;
    return out_v;
}

fragment float4 ps_main(VSOutput in [[stage_in]],
                        texture2d<float> u_tex [[texture(0)]],
                        sampler u_samp [[sampler(0)]]) {
    return u_tex.sample(u_samp, in.uv) * in.color;
}
