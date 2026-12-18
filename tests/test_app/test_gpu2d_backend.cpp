// Epic #339 Stage 2: SdlGpu2dBackend unit & native hardware pixel-parity suite.
// Part 1 always runs (including under SDL_VIDEO_DRIVER=dummy in CI): embedded DXIL/SPIR-V/MSL
// shader selection, CLI --backend gpu|gl|sdl parsing, and safe uninitialized/dummy handling.
// Part 2 runs whenever a real native GPU video driver is available (Direct3D 12, Metal, Vulkan):
// creates an SDL_GPUDevice, renders primitives, blend modes, textures, clip rects, and offscreen
// render targets, and verifies pixel parity against Sdl2dBackend.

#include "ants_app/application.hpp"
#include "ants_app/render_backend_gpu.hpp"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* msg, int line) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "FAIL (line " << line << "): " << msg << "\n";
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void draw_parity_scene(ants::app::IRenderBackend2D& be, int32_t w, int32_t h) {
    using namespace ants::app;
    be.set_logical_size(w, h);
    be.clear(18u, 28u, 42u, 255u);

    // Solid rect, translucent alpha blend, and additive blend
    be.fill_rect(SDL_Rect{10, 10, 60, 40}, Color4u8{200u, 80u, 40u, 255u}, BlendMode::None);
    be.fill_rect(SDL_Rect{30, 20, 60, 40}, Color4u8{40u, 180u, 220u, 128u}, BlendMode::Blend);
    be.fill_rect(SDL_Rect{50, 30, 40, 30}, Color4u8{80u, 60u, 40u, 255u}, BlendMode::Add);

    // Outline rect, point, horizontal/vertical/diagonal lines
    be.draw_rect(SDL_Rect{100, 12, 36, 28}, Color4u8{255u, 220u, 90u, 255u}, BlendMode::Blend);
    be.draw_point(118, 26, Color4u8{255u, 255u, 255u, 255u}, BlendMode::None);
    be.draw_line(12, 70, 92, 70, Color4u8{240u, 120u, 200u, 255u}, BlendMode::None);
    be.draw_line(140, 12, 140, 80, Color4u8{120u, 240u, 160u, 255u}, BlendMode::None);
    be.draw_line(10, 90, 50, 130, Color4u8{255u, 180u, 60u, 255u}, BlendMode::None);

    // Clipped fill (only interior of clip rect should be painted)
    const SDL_Rect clip{160, 20, 40, 30};
    be.set_clip_rect(&clip);
    be.fill_rect(SDL_Rect{150, 10, 80, 60}, Color4u8{90u, 220u, 110u, 255u}, BlendMode::None);
    be.set_clip_rect(nullptr);

    // Static RGBA8 texture with color + alpha modulation
    std::vector<uint8_t> checker(16u * 16u * 4u, 255u);
    for (int32_t y = 0; y < 16; ++y) {
        for (int32_t x = 0; x < 16; ++x) {
            const bool odd = ((x / 4) + (y / 4)) % 2 != 0;
            const size_t idx = (static_cast<size_t>(y) * 16u + static_cast<size_t>(x)) * 4u;
            checker[idx + 0u] = odd ? 255u : 60u;
            checker[idx + 1u] = odd ? 200u : 120u;
            checker[idx + 2u] = odd ? 80u : 240u;
            checker[idx + 3u] = 255u;
        }
    }
    const TextureHandle tex = be.create_texture_rgba(16, 16, TextureAccess::Static, checker.data(), 16 * 4);
    if (tex) {
        be.set_texture_scale_mode(tex, ScaleMode::Nearest);
        be.set_texture_blend_mode(tex, BlendMode::Blend);
        be.set_texture_color_mod(tex, 220u, 240u, 255u);
        be.set_texture_alpha_mod(tex, 200u);
        const SDL_Rect dst{160, 70, 32, 32};
        be.copy(tex, nullptr, &dst);
        be.destroy_texture(tex);
    }

    // Offscreen render target draw -> composite back to canvas
    const TextureHandle rt = be.create_texture_rgba(32, 32, TextureAccess::Target);
    if (rt) {
        if (be.set_render_target(rt)) {
            be.clear(30u, 50u, 90u, 255u);
            be.fill_rect(SDL_Rect{4, 4, 24, 24}, Color4u8{250u, 140u, 40u, 255u}, BlendMode::None);
            be.set_render_target(TextureHandle{0});
        }
        be.set_texture_scale_mode(rt, ScaleMode::Nearest);
        be.set_texture_blend_mode(rt, BlendMode::None);
        const SDL_Rect dst{208, 70, 32, 32};
        be.copy(rt, nullptr, &dst);
        be.destroy_texture(rt);
    }
    be.flush_batch();
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    using namespace ants::app;

    // 1. Embedded multi-API shader format selection & bytecode magic verification
    {
        const GpuShaderSelection none = SdlGpu2dBackend::select_shader_format(0u);
        CHECK(!none.valid());

        const GpuShaderSelection dxil = SdlGpu2dBackend::select_shader_format(SDL_GPU_SHADERFORMAT_DXIL);
        CHECK(dxil.valid());
        CHECK(dxil.format == SDL_GPU_SHADERFORMAT_DXIL);
        CHECK(dxil.vs_size > 16u && dxil.ps_size > 16u);
        // DXIL containers start with the 4-byte "DXBC" magic header
        CHECK(dxil.vs_code[0] == 'D' && dxil.vs_code[1] == 'X' && dxil.vs_code[2] == 'B' && dxil.vs_code[3] == 'C');
        CHECK(dxil.ps_code[0] == 'D' && dxil.ps_code[1] == 'X' && dxil.ps_code[2] == 'B' && dxil.ps_code[3] == 'C');

        const GpuShaderSelection spv = SdlGpu2dBackend::select_shader_format(SDL_GPU_SHADERFORMAT_SPIRV);
        CHECK(spv.valid());
        CHECK(spv.format == SDL_GPU_SHADERFORMAT_SPIRV);
        CHECK(spv.vs_size > 16u && spv.ps_size > 16u);
        // SPIR-V little-endian magic 0x07230203
        const uint32_t vs_magic = static_cast<uint32_t>(spv.vs_code[0]) |
                                  (static_cast<uint32_t>(spv.vs_code[1]) << 8u) |
                                  (static_cast<uint32_t>(spv.vs_code[2]) << 16u) |
                                  (static_cast<uint32_t>(spv.vs_code[3]) << 24u);
        const uint32_t ps_magic = static_cast<uint32_t>(spv.ps_code[0]) |
                                  (static_cast<uint32_t>(spv.ps_code[1]) << 8u) |
                                  (static_cast<uint32_t>(spv.ps_code[2]) << 16u) |
                                  (static_cast<uint32_t>(spv.ps_code[3]) << 24u);
        CHECK(vs_magic == 0x07230203u);
        CHECK(ps_magic == 0x07230203u);

        const GpuShaderSelection msl = SdlGpu2dBackend::select_shader_format(SDL_GPU_SHADERFORMAT_MSL);
        CHECK(msl.valid());
        CHECK(msl.format == SDL_GPU_SHADERFORMAT_MSL);
        const std::string msl_str(reinterpret_cast<const char*>(msl.vs_code), msl.vs_size);
        CHECK(msl_str.find("vs_main") != std::string::npos);
        CHECK(msl_str.find("ps_main") != std::string::npos);

        // Priority order when multiple formats are supported: DXIL -> SPIR-V -> MSL
        const GpuShaderSelection all = SdlGpu2dBackend::select_shader_format(SdlGpu2dBackend::supported_shader_formats());
        CHECK(all.format == SDL_GPU_SHADERFORMAT_DXIL);
        const GpuShaderSelection vk_mtl = SdlGpu2dBackend::select_shader_format(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL);
        CHECK(vk_mtl.format == SDL_GPU_SHADERFORMAT_SPIRV);
    }

    // 2. CLI --backend gpu|gl|sdl parsing & headless lock
    {
        char a0[] = "ants";
        char a1[] = "--backend";
        char a2[] = "gpu";
        char* v_gpu[] = {a0, a1, a2};
        const ApplicationConfig cfg_gpu = Application::parse_arguments(3, v_gpu);
        CHECK(cfg_gpu.startup_error.empty());
        CHECK(cfg_gpu.gpu_backend && !cfg_gpu.gl_backend);

        char eq_gpu[] = "--backend=gpu";
        char* v_eq[] = {a0, eq_gpu};
        const ApplicationConfig cfg_eq = Application::parse_arguments(2, v_eq);
        CHECK(cfg_eq.startup_error.empty());
        CHECK(cfg_eq.gpu_backend && !cfg_eq.gl_backend);

        char eq_sdl[] = "--backend=sdl";
        char* v_sdl[] = {a0, eq_sdl};
        const ApplicationConfig cfg_sdl = Application::parse_arguments(2, v_sdl);
        CHECK(cfg_sdl.startup_error.empty());
        CHECK(!cfg_sdl.gpu_backend && !cfg_sdl.gl_backend);

        char eq_gl[] = "--backend=gl";
        char* v_gl[] = {a0, eq_gl};
        const ApplicationConfig cfg_gl = Application::parse_arguments(2, v_gl);
        CHECK(cfg_gl.startup_error.empty());
        CHECK(!cfg_gl.gpu_backend && cfg_gl.gl_backend);

        char hl[] = "--headless";
        char* v_hl[] = {a0, eq_gpu, hl};
        const ApplicationConfig cfg_hl = Application::parse_arguments(3, v_hl);
        CHECK(cfg_hl.startup_error.empty());
        CHECK(!cfg_hl.gpu_backend && !cfg_hl.gl_backend);

        char eq_bad[] = "--backend=bogus";
        char* v_bad[] = {a0, eq_bad};
        const ApplicationConfig cfg_bad = Application::parse_arguments(2, v_bad);
        CHECK(!cfg_bad.startup_error.empty());
    }

    // 3. Uninitialized SdlGpu2dBackend safety
    {
        SdlGpu2dBackend uninit;
        CHECK(uninit.kind() == BackendKind::Gpu2d);
        CHECK(!uninit.supports_render_targets());
        CHECK(uninit.gpu_device() == nullptr);
        CHECK(!uninit.init(nullptr));
        CHECK(!uninit.last_error().empty());
    }

    // 4. Native SDL_GPU hardware test (Direct3D 12 / Metal / Vulkan) vs Sdl2dBackend parity
    if (SDL_Init(SDL_INIT_VIDEO)) {
        const char* vid = SDL_GetCurrentVideoDriver();
        const bool is_dummy = (vid != nullptr && std::strcmp(vid, "dummy") == 0);
        if (!is_dummy) {
            constexpr int32_t kW = 256;
            constexpr int32_t kH = 160;
            SDL_Window* gpu_win = SDL_CreateWindow("gpu2d_test", kW, kH, SDL_WINDOW_HIDDEN);
            SDL_Window* sdl_win = SDL_CreateWindow("sdl2d_ref", kW, kH, SDL_WINDOW_HIDDEN);
            if (gpu_win != nullptr && sdl_win != nullptr) {
                SdlGpu2dBackend gpu_be;
                Sdl2dBackend sdl_be;
                if (gpu_be.init(gpu_win) && sdl_be.init(sdl_win)) {
                    std::cout << "[test_gpu2d_backend] Active native SDL_GPU driver: " << gpu_be.driver_name() << "\n";
                    CHECK(gpu_be.gpu_device() != nullptr);
                    CHECK(!gpu_be.driver_name().empty());
                    CHECK(gpu_be.active_shader_format() != 0u);

                    draw_parity_scene(gpu_be, kW, kH);
                    draw_parity_scene(sdl_be, kW, kH);

                    std::vector<uint8_t> gpu_px(static_cast<size_t>(kW) * static_cast<size_t>(kH) * 4u, 0u);
                    std::vector<uint8_t> sdl_px(static_cast<size_t>(kW) * static_cast<size_t>(kH) * 4u, 0u);
                    CHECK(gpu_be.read_pixels_rgba(nullptr, gpu_px.data(), kW * 4));
                    CHECK(sdl_be.read_pixels_rgba(nullptr, sdl_px.data(), kW * 4));

                    int max_diff = 0;
                    int mismatched = 0;
                    for (size_t i = 0; i < gpu_px.size(); i += 4u) {
                        const int dr = std::abs(static_cast<int>(gpu_px[i + 0u]) - static_cast<int>(sdl_px[i + 0u]));
                        const int dg = std::abs(static_cast<int>(gpu_px[i + 1u]) - static_cast<int>(sdl_px[i + 1u]));
                        const int db = std::abs(static_cast<int>(gpu_px[i + 2u]) - static_cast<int>(sdl_px[i + 2u]));
                        const int d = std::max(dr, std::max(dg, db));
                        if (d > max_diff) max_diff = d;
                        if (d > 2) ++mismatched;
                    }
                    std::cout << "[test_gpu2d_backend] Parity vs Sdl2dBackend (" << kW << "x" << kH
                              << "): max_rgb_diff=" << max_diff << " mismatched_gt2=" << mismatched << "\n";
                    CHECK(max_diff <= 2);
                    CHECK(mismatched == 0);

                    // Verify swapchain present runs cleanly
                    gpu_be.present();
                    gpu_be.shutdown();
                    sdl_be.shutdown();
                } else {
                    std::cout << "[test_gpu2d_backend] Hardware SDL_GPU skipped: " << gpu_be.last_error() << "\n";
                }
            }
            if (gpu_win != nullptr) SDL_DestroyWindow(gpu_win);
            if (sdl_win != nullptr) SDL_DestroyWindow(sdl_win);
        }
        SDL_Quit();
    }

    std::cout << "[test_gpu2d_backend] Passed: " << g_pass << ", Failed: " << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
