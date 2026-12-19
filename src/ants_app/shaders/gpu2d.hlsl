// Unified HLSL 6.0 source for SdlGpu2dBackend (Epic #339 Stage 2).
// Compiles to BOTH Direct3D 12 DXIL and Vulkan SPIR-V via tools/compile_gpu_shaders.py (dxc).
//
// SDL_GPU resource binding convention (SDL3/SDL_gpu.h):
//   Vertex uniform slot 0:     DXIL (b0, space1) | SPIR-V (set 1, binding 0)
//   Fragment sampler slot 0:   DXIL (t0/s0, space2) | SPIR-V combined image sampler (set 2, binding 0)
//   Vertex inputs:             TEXCOORD0..2 -> locations 0..2

struct VSInput {
    float2 pos   : TEXCOORD0;
    float2 uv    : TEXCOORD1;
    float4 color : TEXCOORD2;
};

struct VSOutput {
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
    float4 color    : TEXCOORD1;
};

[[vk::binding(0, 1)]]
cbuffer Gpu2dUniforms : register(b0, space1) {
    float2 u_proj_size;
    float  u_flip_y;
    float  u_pad;
};

VSOutput vs_main(VSInput input) {
    VSOutput out_v;
    float nx = (input.pos.x / u_proj_size.x) * 2.0f - 1.0f;
    float ny = u_flip_y * (1.0f - (input.pos.y / u_proj_size.y) * 2.0f);
    out_v.position = float4(nx, ny, 0.0f, 1.0f);
    out_v.uv = input.uv;
    out_v.color = input.color;
    return out_v;
}

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> u_tex : register(t0, space2);

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState u_samp : register(s0, space2);

float4 ps_main(VSOutput input) : SV_Target0 {
    return u_tex.Sample(u_samp, input.uv) * input.color;
}
