// Stage 2B fullscreen composite: resolves the HDR scene target into the shared 2D HUD canvas (one
// swapchain). ps_composite_easu ports the OpenGL FSR 1 path (web_dynamic_res.hpp kWebFsr1Fs: 12-tap
// EASU + inline RCAS) for render scales below 1.0; ps_composite_blit is the native-resolution copy.
// Both apply exposure, ACES-fitted tone mapping and sRGB encoding (the canvas is RGBA8 UNORM holding
// sRGB-encoded values, the same as every 2D HUD texture).
// Entry points: vs_fullscreen, ps_composite_easu, ps_composite_blit.

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
Texture2D<float4> u_scene_tex : register(t0, space2);

[[vk::combinedImageSampler]][[vk::binding(0, 2)]]
SamplerState u_scene_samp : register(s0, space2);

[[vk::binding(0, 3)]]
cbuffer Gpu3dCompositeFS : register(b0, space3) {
    float4 u_src_size;   // xy = scene size (pixels), zw = 1 / size
    float4 u_uv_rect;    // xy = uv offset, zw = uv scale of the rendered region inside the scene target
    float4 u_post;       // x = RCAS sharpness [0, 1], y = exposure, z = output alpha, w = unused
};

struct FullscreenOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
};

FullscreenOut vs_fullscreen(uint vid : SV_VertexID) {
    FullscreenOut o;
    float2 p = float2(float((vid << 1) & 2u), float(vid & 2u));
    o.uv = p;
    o.position = float4(p.x * 2.0f - 1.0f, 1.0f - p.y * 2.0f, 0.0f, 1.0f);
    return o;
}

// Troy Sobotka AgX Filmic tone mapping (Stage 2D Hyperrealism parity with renderer_3d_hyperrealism.cpp):
// deep blacks, creamy sunlit highlights, crisp ~5800K natural midday outdoor white balance, single sRGB encode.
float3 agx_default_contrast(float3 x) {
    float3 x2 = x * x;
    float3 x4 = x2 * x2;
    return 15.5f * x4 * x2 - 40.14f * x4 * x + 31.96f * x4 - 6.868f * x2 * x + 0.4298f * x2 + 0.1191f * x - 0.00232f;
}

float3 agx_tonemap(float3 val) {
    // Row-major HLSL matrices (each row sums to 1.0, inset * outset == I).
    static const float3x3 kAgxInset = float3x3(
        0.842479062253094f,  0.0784335999999992f, 0.0792237451477643f,
        0.0423282422610123f, 0.878468636469772f,  0.0791661274605434f,
        0.0423756549057051f, 0.0784336f,          0.879142973793104f);
    static const float3x3 kAgxOutset = float3x3(
        1.19687900512017f,  -0.0980208811401368f, -0.0990297440797205f,
       -0.0528968517574562f, 1.15190312990417f,   -0.0989611768448433f,
       -0.0529716355144438f,-0.0980434501171241f,  1.15107367264116f);
    val = max(val, float3(1e-6f, 1e-6f, 1e-6f));
    val = mul(kAgxInset, val);
    val = saturate((log2(val) - (-12.47393f)) / (4.026069f - (-12.47393f)));
    val = agx_default_contrast(val);
    val = saturate(mul(kAgxOutset, val));
    // AgX sRGB-domain curve back to linear with cinema contrast boost (2.2 * 1.04 = 2.288) and subtle vibrance lift.
    float3 lin = pow(max(val, 1e-6f), 2.288f);
    float l = dot(lin, float3(0.2126f, 0.7152f, 0.0722f));
    return saturate(lerp(float3(l, l, l), lin, 1.14f));
}

float3 tonemap_encode(float3 hdr) {
    // Natural ~5800K midday outdoor white balance + AgX exposure calibrated for rich sunlit midtones.
    float3 x = max(hdr * u_post.y * 0.92f, 0.0f) * float3(0.972f, 1.000f, 1.036f);
    float3 mapped = agx_tonemap(x);
    float3 lo = mapped * 12.92f;
    float3 hi = 1.055f * pow(max(mapped, 1e-6f), 1.0f / 2.4f) - 0.055f;
    return lerp(lo, hi, step(0.0031308f, mapped));
}

float3 scene_tap(float2 uv) {
    return u_scene_tex.SampleLevel(u_scene_samp, uv, 0.0f).rgb;
}

float fsr_luma(float3 c) {
    return 0.5f * c.g + 0.25f * (c.r + c.b);
}

void fsr_dir_tap(inout float2 dir, inout float len, float w, float l_a, float l_b, float l_c, float l_d, float l_e) {
    float dc = l_d - l_c;
    float cb = l_c - l_b;
    float len_x = max(abs(dc), abs(cb));
    len_x = len_x > 1e-5f ? (1.0f / len_x) : 0.0f;
    float dir_x = l_d - l_b;
    dir.x += dir_x * w;
    len_x = saturate(abs(dir_x) * len_x);
    len += len_x * len_x * w;
    float ec = l_e - l_c;
    float ca = l_c - l_a;
    float len_y = max(abs(ec), abs(ca));
    len_y = len_y > 1e-5f ? (1.0f / len_y) : 0.0f;
    float dir_y = l_e - l_a;
    dir.y += dir_y * w;
    len_y = saturate(abs(dir_y) * len_y);
    len += len_y * len_y * w;
}

void fsr_tap(inout float3 acc_c, inout float acc_w, float2 off, float2 dir, float2 len2, float lob, float clp, float3 c) {
    float2 v;
    v.x = off.x * dir.x + off.y * dir.y;
    v.y = off.x * (-dir.y) + off.y * dir.x;
    v *= len2;
    float d2 = min(dot(v, v), clp);
    float w_b = 0.4f * d2 - 1.0f;
    float w_a = lob * d2 - 1.0f;
    w_b *= w_b;
    w_a *= w_a;
    w_b = (25.0f / 16.0f) * w_b - (25.0f / 16.0f - 1.0f);
    float w = w_b * w_a;
    acc_c += c * w;
    acc_w += w;
}

float3 fsr_easu(float2 uv) {
    float2 inv = u_src_size.zw;
    float2 pp = uv * u_src_size.xy - 0.5f;
    float2 fp = floor(pp);
    pp -= fp;
    float2 p0 = (fp + 0.5f) * inv;
    float3 b = scene_tap(p0 + float2( 0.0f, -1.0f) * inv);
    float3 c = scene_tap(p0 + float2( 1.0f, -1.0f) * inv);
    float3 e = scene_tap(p0 + float2(-1.0f,  0.0f) * inv);
    float3 f = scene_tap(p0);
    float3 g = scene_tap(p0 + float2( 1.0f,  0.0f) * inv);
    float3 h = scene_tap(p0 + float2( 2.0f,  0.0f) * inv);
    float3 i = scene_tap(p0 + float2(-1.0f,  1.0f) * inv);
    float3 j = scene_tap(p0 + float2( 0.0f,  1.0f) * inv);
    float3 k = scene_tap(p0 + float2( 1.0f,  1.0f) * inv);
    float3 l = scene_tap(p0 + float2( 2.0f,  1.0f) * inv);
    float3 n = scene_tap(p0 + float2( 0.0f,  2.0f) * inv);
    float3 o = scene_tap(p0 + float2( 1.0f,  2.0f) * inv);
    float b_l = fsr_luma(b), c_l = fsr_luma(c);
    float e_l = fsr_luma(e), f_l = fsr_luma(f), g_l = fsr_luma(g), h_l = fsr_luma(h);
    float i_l = fsr_luma(i), j_l = fsr_luma(j), k_l = fsr_luma(k), l_l = fsr_luma(l);
    float n_l = fsr_luma(n), o_l = fsr_luma(o);
    float2 dir = float2(0.0f, 0.0f);
    float len = 0.0f;
    fsr_dir_tap(dir, len, (1.0f - pp.x) * (1.0f - pp.y), b_l, e_l, f_l, g_l, j_l);
    fsr_dir_tap(dir, len, pp.x * (1.0f - pp.y),          c_l, f_l, g_l, h_l, k_l);
    fsr_dir_tap(dir, len, (1.0f - pp.x) * pp.y,          f_l, i_l, j_l, k_l, n_l);
    fsr_dir_tap(dir, len, pp.x * pp.y,                   g_l, j_l, k_l, l_l, o_l);
    float dir_r = dot(dir, dir);
    if (dir_r < (1.0f / 32768.0f)) {
        dir = float2(1.0f, 0.0f);
    } else {
        dir *= rsqrt(dir_r);
    }
    len = len * 0.5f;
    len *= len;
    float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    float2 len2 = float2(1.0f + (stretch - 1.0f) * len, 1.0f - 0.5f * len);
    float lob = 0.5f + ((1.0f / 4.0f - 0.04f) - 0.5f) * len;
    float clp = 1.0f / lob;
    float3 min4 = min(min(f, g), min(j, k));
    float3 max4 = max(max(f, g), max(j, k));
    float3 acc_c = float3(0.0f, 0.0f, 0.0f);
    float acc_w = 0.0f;
    fsr_tap(acc_c, acc_w, float2( 0.0f, -1.0f) - pp, dir, len2, lob, clp, b);
    fsr_tap(acc_c, acc_w, float2( 1.0f, -1.0f) - pp, dir, len2, lob, clp, c);
    fsr_tap(acc_c, acc_w, float2(-1.0f,  0.0f) - pp, dir, len2, lob, clp, e);
    fsr_tap(acc_c, acc_w, float2( 0.0f,  0.0f) - pp, dir, len2, lob, clp, f);
    fsr_tap(acc_c, acc_w, float2( 1.0f,  0.0f) - pp, dir, len2, lob, clp, g);
    fsr_tap(acc_c, acc_w, float2( 2.0f,  0.0f) - pp, dir, len2, lob, clp, h);
    fsr_tap(acc_c, acc_w, float2(-1.0f,  1.0f) - pp, dir, len2, lob, clp, i);
    fsr_tap(acc_c, acc_w, float2( 0.0f,  1.0f) - pp, dir, len2, lob, clp, j);
    fsr_tap(acc_c, acc_w, float2( 1.0f,  1.0f) - pp, dir, len2, lob, clp, k);
    fsr_tap(acc_c, acc_w, float2( 2.0f,  1.0f) - pp, dir, len2, lob, clp, l);
    fsr_tap(acc_c, acc_w, float2( 0.0f,  2.0f) - pp, dir, len2, lob, clp, n);
    fsr_tap(acc_c, acc_w, float2( 1.0f,  2.0f) - pp, dir, len2, lob, clp, o);
    float3 easu = clamp(acc_c / max(acc_w, 1e-5f), min4, max4);
    if (u_post.x > 0.001f) {
        float3 n_u = scene_tap(uv + float2(0.0f, -inv.y));
        float3 n_d = scene_tap(uv + float2(0.0f,  inv.y));
        float3 n_lf = scene_tap(uv + float2(-inv.x, 0.0f));
        float3 n_r = scene_tap(uv + float2( inv.x, 0.0f));
        float3 mn = min(easu, min(min(n_u, n_d), min(n_lf, n_r)));
        float3 mx = max(easu, max(max(n_u, n_d), max(n_lf, n_r)));
        float3 amp = saturate(min(mn, 1.0f - mx) / max(mx, 1e-4f));
        float w = -0.18f * saturate(u_post.x) * sqrt(min(amp.r, min(amp.g, amp.b)));
        easu = (easu + w * (n_u + n_d + n_lf + n_r)) / (1.0f + 4.0f * w);
    }
    return max(easu, 0.0f);
}

float4 ps_composite_easu(FullscreenOut input) : SV_Target0 {
    float2 uv = u_uv_rect.xy + input.uv * u_uv_rect.zw;
    return float4(tonemap_encode(fsr_easu(uv)), u_post.z);
}

float4 ps_composite_blit(FullscreenOut input) : SV_Target0 {
    float2 uv = u_uv_rect.xy + input.uv * u_uv_rect.zw;
    return float4(tonemap_encode(scene_tap(uv)), u_post.z);
}
