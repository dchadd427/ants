// The units of the renderer: software cursor, y-sorted world entities (plants, ants, visual effects, flower
// droppers), and view-container overlays (burn overlays, selection markers, hill brackets, transients, score
// bubbles). All entity selection, Fog-of-War gating, sub-tick clip prediction, and sorting happen in scene_list.cpp;
// this file draws strictly from SceneList.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "ants_app/health_marks.hpp"
#include "ants_app/sdl_platform.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/swimmer_bounds.hpp"
#include "ants_app/render3d/renderer_3d.hpp"

#if defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #undef near
  #undef far
  #undef DrawText
#endif

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>

extern "C" {
EM_JS(int, ants_web_pointer_locked, (), {
    try {
        return (typeof document !== "undefined" &&
                (document.pointerLockElement || document.webkitPointerLockElement || document.mozPointerLockElement))
            ? 1 : 0;
    } catch (e) {
        return 0;
    }
});

EM_JS(int, ants_web_cursor_bake, (int idx, const uint8_t* rgba, int w, int h, int target_px, int hot_x, int hot_y), {
    try {
        if (typeof document === "undefined" || typeof window === "undefined") return 0;
        if (idx < 0 || !rgba || w <= 0 || h <= 0) return 0;
        var size = Math.max(16, Math.min(64, target_px | 0));
        var hx = Math.max(0, Math.min(size - 1, hot_x | 0));
        var hy = Math.max(0, Math.min(size - 1, hot_y | 0));
        var heap = (typeof Module !== "undefined" && Module.HEAPU8)
            ? Module.HEAPU8
            : (typeof HEAPU8 !== "undefined" ? HEAPU8 : null);
        if (!heap) return 0;
        var ptr = rgba >>> 0;
        var byteLen = w * h * 4;
        if (ptr + byteLen > heap.length) return 0;

        var srcCanvas = document.createElement("canvas");
        srcCanvas.width = w;
        srcCanvas.height = h;
        var srcCtx = srcCanvas.getContext("2d");
        if (!srcCtx) return 0;
        var imgData = srcCtx.createImageData(w, h);
        imgData.data.set(heap.subarray(ptr, ptr + byteLen));
        srcCtx.putImageData(imgData, 0, 0);

        var dstCanvas = document.createElement("canvas");
        dstCanvas.width = size;
        dstCanvas.height = size;
        var dstCtx = dstCanvas.getContext("2d");
        if (!dstCtx) return 0;
        dstCtx.imageSmoothingEnabled = true;
        if ("imageSmoothingQuality" in dstCtx) dstCtx.imageSmoothingQuality = "high";
        dstCtx.clearRect(0, 0, size, size);
        dstCtx.drawImage(srcCanvas, 0, 0, w, h, 0, 0, size, size);

        var dataUrl = dstCanvas.toDataURL("image/png");
        if (!dataUrl || dataUrl.indexOf("data:image/png") !== 0) return 0;
        if (!window._antsWebCursors) window._antsWebCursors = {};
        var q = String.fromCharCode(34);
        window._antsWebCursors[idx] = "url(" + q + dataUrl + q + ") " + hx + " " + hy + ", auto";
        return 1;
    } catch (e) {
        return 0;
    }
});

EM_JS(void, ants_web_cursor_apply, (int idx), {
    try {
        if (typeof document === "undefined" || typeof window === "undefined") return;
        if (document.pointerLockElement || document.webkitPointerLockElement || document.mozPointerLockElement) return;
        var cursors = window._antsWebCursors;
        if (!cursors) return;
        var cssVal = cursors[idx] || cursors[0];
        if (!cssVal) return;
        var canvas = document.getElementById("canvas") || (typeof Module !== "undefined" ? Module.canvas : null);
        if (!canvas || !canvas.style) return;
        var cur = canvas.style.cursor;
        if (window._antsWebCursorApplied !== cssVal || !cur || cur === "default" || cur === "none" || cur === "auto") {
            canvas.style.cursor = cssVal;
            window._antsWebCursorApplied = cssVal;
        }
    } catch (e) {}
});

EM_JS(void, ants_web_cursor_restore, (), {
    try {
        if (typeof window !== "undefined") window._antsWebCursorApplied = "";
        if (typeof document === "undefined") return;
        var canvas = document.getElementById("canvas") || (typeof Module !== "undefined" ? Module.canvas : null);
        if (canvas && canvas.style && canvas.style.cursor !== "") {
            canvas.style.cursor = "";
        }
    } catch (e) {}
});

EM_JS(void, ants_web_cursor_clear, (), {
    try {
        if (typeof window !== "undefined") {
            window._antsWebCursors = {};
            window._antsWebCursorApplied = "";
        }
        if (typeof document === "undefined") return;
        var canvas = document.getElementById("canvas") || (typeof Module !== "undefined" ? Module.canvas : null);
        if (canvas && canvas.style && canvas.style.cursor !== "") {
            canvas.style.cursor = "";
        }
    } catch (e) {}
});
}
#endif

namespace ants::app {

namespace {

// 100% original procedural 3D-HUD static tactical corner brackets for selected ants and anthills.
// Replaces all 1998 CHD `ears`/`hillears` bitmap sprites in 3D mode (2D Classic never calls this).
void draw_modern_brackets_3d(IRenderBackend2D& backend,
                             render3d::OverlayProjection::Point center,
                             float cy_off,
                             float half_w,
                             float half_h,
                             float zoom,
                             Color4u8 core_color,
                             Color4u8 accent_color,
                             bool is_hill) {
    const float z = zoom;
    const float z_ui = std::clamp(z, 0.55f, 1.75f);

    // Only size is integral. Every span shares the same unrounded translation.
    center.y += cy_off * z;
    const int32_t x1 = std::max(6, static_cast<int32_t>(std::lround(half_w * z)));
    const int32_t y1 = std::max(6, static_cast<int32_t>(std::lround(half_h * z)));
    const int32_t x0 = -x1;
    const int32_t y0 = -y1;

    const int32_t thick = std::clamp(static_cast<int32_t>(std::lround((is_hill ? 3.0f : 2.2f) * z_ui)),
                                     2, is_hill ? 5 : 4);
    const int32_t max_aw = std::max(thick + 2, (x1 - x0) / 3);
    const int32_t max_ah = std::max(thick + 2, (y1 - y0) / 3);
    const int32_t arm_w = std::clamp(static_cast<int32_t>(std::lround((is_hill ? 20.0f : 8.5f) * z_ui)),
                                     std::min(is_hill ? 10 : 5, max_aw), max_aw);
    const int32_t arm_h = std::clamp(static_cast<int32_t>(std::lround((is_hill ? 18.0f : 8.5f) * z_ui)),
                                     std::min(is_hill ? 10 : 5, max_ah), max_ah);

    const Color4u8 halo{6, 10, 14, 215};
    const Color4u8 glint{255, 255, 255, is_hill ? uint8_t{150} : uint8_t{135}};

    auto fill_span = [&](int32_t xa, int32_t ya, int32_t xb, int32_t yb, Color4u8 col) {
        const int32_t rx0 = std::min(xa, xb);
        const int32_t ry0 = std::min(ya, yb);
        const int32_t rw = std::max(xa, xb) - rx0 + 1;
        const int32_t rh = std::max(ya, yb) - ry0 + 1;
        if (rw > 0 && rh > 0) {
            backend.fill_rect_offset(SDL_Rect{rx0, ry0, rw, rh}, center.x, center.y, col, BlendMode::Blend);
        }
    };

    auto draw_corner = [&](int32_t cx, int32_t cy, int32_t dx, int32_t dy) {
        // 1. Crisp 1px dark outer drop-shadow halo for readability on bright gravel & dark mud.
        fill_span(cx, cy - dy, cx + dx * arm_w, cy + dy * thick, halo);
        fill_span(cx - dx, cy, cx + dx * thick, cy + dy * arm_h, halo);

        // 2. Sharp beveled L-shaped tactical corner bracket (1px chamfer at outer vertex (cx, cy)).
        fill_span(cx + dx, cy, cx + dx * (arm_w - 1), cy + dy * (thick - 1), core_color);
        fill_span(cx, cy + dy, cx + dx * (thick - 1), cy + dy * (arm_h - 1), core_color);

        // 3. Subtle inner specular glint along the inside elbow.
        const int32_t inner_x = cx + dx * (thick - 1);
        const int32_t inner_y = cy + dy * (thick - 1);
        const int32_t gx_end = cx + dx * std::min(arm_w - 2, std::max(thick, arm_w / 2));
        const int32_t gy_end = cy + dy * std::min(arm_h - 2, std::max(thick, arm_h / 2));
        fill_span(inner_x, inner_y, gx_end, inner_y, glint);
        fill_span(inner_x, inner_y, inner_x, gy_end, glint);

        // 4. Anthill subtle warm-gold outer corner rim accent.
        if (is_hill && accent_color.a > 0u) {
            const int32_t tip_w = std::min(arm_w - 2, thick + 5);
            const int32_t tip_h = std::min(arm_h - 2, thick + 5);
            fill_span(cx + dx, cy, cx + dx * tip_w, cy, accent_color);
            fill_span(cx, cy + dy, cx, cy + dy * tip_h, accent_color);
        }
    };

    draw_corner(x0, y0, +1, +1);  // Top-left
    draw_corner(x1, y0, -1, +1);  // Top-right
    draw_corner(x0, y1, +1, -1);  // Bottom-left
    draw_corner(x1, y1, -1, -1);  // Bottom-right
}

// Procedural modern cursor fallback used ONLY in 3D mode if 3D cursor textures are unavailable,
// guaranteeing zero 1998 CHD cursor sprites ever render in 3D mode.
void draw_procedural_cursor_3d(IRenderBackend2D& backend,
                               const LayoutRect& picture,
                               const LayoutPoint& origin,
                               CursorType type,
                               int32_t sx,
                               int32_t sy) {
    const int32_t cx = picture.x + origin.x + sx;
    const int32_t cy = picture.y + origin.y + sy;
    const Color4u8 dark{8, 12, 16, 235};
    const Color4u8 ivory{246, 249, 252, 255};
    const Color4u8 emerald{76, 235, 152, 255};
    const Color4u8 crimson{242, 86, 94, 255};
    const Color4u8 gold{246, 198, 92, 255};

    if (type == CursorType::Attack || type == CursorType::ThiefTarget) {
        const Color4u8 col = (type == CursorType::Attack) ? crimson : gold;
        backend.fill_rect(SDL_Rect{cx - 9, cy - 2, 19, 5}, dark, BlendMode::Blend);
        backend.fill_rect(SDL_Rect{cx - 2, cy - 9, 5, 19}, dark, BlendMode::Blend);
        backend.fill_rect(SDL_Rect{cx - 8, cy - 1, 6, 3}, col, BlendMode::Blend);
        backend.fill_rect(SDL_Rect{cx + 3, cy - 1, 6, 3}, col, BlendMode::Blend);
        backend.fill_rect(SDL_Rect{cx - 1, cy - 8, 3, 6}, col, BlendMode::Blend);
        backend.fill_rect(SDL_Rect{cx - 1, cy + 3, 3, 6}, col, BlendMode::Blend);
        backend.fill_rect(SDL_Rect{cx - 1, cy - 1, 3, 3}, ivory, BlendMode::Blend);
        return;
    }

    const Color4u8 accent = (type == CursorType::Move || type == CursorType::Select) ? emerald
                          : (type == CursorType::Food) ? gold : ivory;
    // Crisp stepped tactical pointer arrow anchored at hot-spot (cx, cy).
    for (int32_t row = 0; row < 15; ++row) {
        const int32_t span = (row < 11) ? (row + 1) : std::max<int32_t>(2, 15 - row);
        backend.fill_rect(SDL_Rect{cx - 1, cy + row - 1, span + 3, 3}, dark, BlendMode::Blend);
    }
    for (int32_t row = 0; row < 14; ++row) {
        const int32_t span = (row < 10) ? (row + 1) : std::max<int32_t>(2, 14 - row);
        backend.fill_rect(SDL_Rect{cx, cy + row, span, 1}, (row <= 1) ? ivory : accent, BlendMode::Blend);
    }
}

struct Cursor3dDef {
    const char* file;
    float hot_u;  // normalized hotspot X in [0, 1] (resolution-independent for 64x64 / 96x96 masters)
    float hot_v;  // normalized hotspot Y in [0, 1]
};

constexpr std::array<Cursor3dDef, 15> kCursor3dDefs = {{
    {"normal.png",     0.0625f,  0.0625f},  // 0: Normal
    {"select.png",     0.5f,     0.5f},     // 1: Select
    {"move.png",       0.5f,     0.5f},     // 2: Move
    {"target.png",     0.5f,     0.5f},     // 3: ThiefTarget / Target
    {"attack.png",     0.5f,     0.5f},     // 4: Attack
    {"scroll_n.png",   0.5f,     0.09375f}, // 5: ScrollN
    {"scroll_ne.png",  0.90625f, 0.09375f}, // 6: ScrollNE
    {"scroll_e.png",   0.90625f, 0.5f},     // 7: ScrollE
    {"scroll_se.png",  0.90625f, 0.90625f}, // 8: ScrollSE
    {"scroll_s.png",   0.5f,     0.90625f}, // 9: ScrollS
    {"scroll_sw.png",  0.09375f, 0.90625f}, // 10: ScrollSW
    {"scroll_w.png",   0.09375f, 0.5f},     // 11: ScrollW
    {"scroll_nw.png",  0.09375f, 0.09375f}, // 12: ScrollNW
    {"food.png",       0.5f,     0.5f},     // 13: Food
    {"ping.png",       0.5f,     0.5f},     // 14: Ping
}};

int32_t cursor_logical_px(int slider_val) noexcept {
    const int v = std::clamp(slider_val, 0, 99);
    // Default (50) -> crisp 32 px matching classic RTS pointer scale; range 18..64 px.
    if (v <= 50) {
        return 18 + static_cast<int32_t>(std::lround(static_cast<double>(v) * (14.0 / 50.0)));
    }
    return 32 + static_cast<int32_t>(std::lround(static_cast<double>(v - 50) * (32.0 / 49.0)));
}

bool load_cursor_png_file(const std::string& path, DecodedImage& out) {
    if (path.empty()) return false;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamoff pos = in.tellg();
    if (pos <= 0 || pos > 4 * 1024 * 1024) return false;
    const auto sz = static_cast<std::streamsize>(pos);
    std::vector<uint8_t> bytes(static_cast<size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), sz)) return false;
    return decode_png_rgba(bytes.data(), bytes.size(), out);
}

#if !defined(__EMSCRIPTEN__)
std::vector<uint8_t> scale_rgba_bilinear(const uint8_t* src, int32_t sw, int32_t sh, int32_t dw, int32_t dh) {
    std::vector<uint8_t> dst(static_cast<size_t>(dw) * static_cast<size_t>(dh) * 4u, 0u);
    if (sw == dw && sh == dh) {
        std::copy_n(src, dst.size(), dst.data());
        return dst;
    }
    // Box/area filter when downscaling (e.g. 96x96 master -> 32x32 cursor) for crisp anti-aliased edges.
    if (sw > dw && sh > dh) {
        const float sx_scale = static_cast<float>(sw) / static_cast<float>(dw);
        const float sy_scale = static_cast<float>(sh) / static_cast<float>(dh);
        for (int32_t y = 0; y < dh; ++y) {
            const float sy0 = static_cast<float>(y) * sy_scale;
            const float sy1 = static_cast<float>(y + 1) * sy_scale;
            const int32_t iy0 = std::clamp(static_cast<int32_t>(std::floor(sy0)), 0, sh - 1);
            const int32_t iy1 = std::clamp(static_cast<int32_t>(std::ceil(sy1)), iy0 + 1, sh);
            for (int32_t x = 0; x < dw; ++x) {
                const float sx0 = static_cast<float>(x) * sx_scale;
                const float sx1 = static_cast<float>(x + 1) * sx_scale;
                const int32_t ix0 = std::clamp(static_cast<int32_t>(std::floor(sx0)), 0, sw - 1);
                const int32_t ix1 = std::clamp(static_cast<int32_t>(std::ceil(sx1)), ix0 + 1, sw);
                float r_sum = 0.0f, g_sum = 0.0f, b_sum = 0.0f, a_sum = 0.0f, w_sum = 0.0f;
                for (int32_t iy = iy0; iy < iy1; ++iy) {
                    const float wy = std::min(sy1, static_cast<float>(iy + 1)) - std::max(sy0, static_cast<float>(iy));
                    for (int32_t ix = ix0; ix < ix1; ++ix) {
                        const float wx = std::min(sx1, static_cast<float>(ix + 1)) - std::max(sx0, static_cast<float>(ix));
                        const float w = wx * wy;
                        const size_t si = (static_cast<size_t>(iy) * static_cast<size_t>(sw) + static_cast<size_t>(ix)) * 4u;
                        const float a = static_cast<float>(src[si + 3]) * (1.0f / 255.0f);
                        const float wa = w * a;
                        r_sum += static_cast<float>(src[si + 0]) * wa;
                        g_sum += static_cast<float>(src[si + 1]) * wa;
                        b_sum += static_cast<float>(src[si + 2]) * wa;
                        a_sum += a * w;
                        w_sum += w;
                    }
                }
                const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(dw) + static_cast<size_t>(x)) * 4u;
                const float out_a = (w_sum > 0.0f) ? (a_sum / w_sum) : 0.0f;
                if (a_sum > 1e-5f) {
                    dst[o + 0] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(r_sum / a_sum)), 0, 255));
                    dst[o + 1] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(g_sum / a_sum)), 0, 255));
                    dst[o + 2] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(b_sum / a_sum)), 0, 255));
                }
                dst[o + 3] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(out_a * 255.0f)), 0, 255));
            }
        }
        return dst;
    }
    for (int32_t y = 0; y < dh; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(sh) / static_cast<float>(dh) - 0.5f;
        const int32_t y0 = std::clamp(static_cast<int32_t>(std::floor(fy)), 0, sh - 1);
        const int32_t y1 = std::min(y0 + 1, sh - 1);
        const float ty = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
        for (int32_t x = 0; x < dw; ++x) {
            const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(sw) / static_cast<float>(dw) - 0.5f;
            const int32_t x0 = std::clamp(static_cast<int32_t>(std::floor(fx)), 0, sw - 1);
            const int32_t x1 = std::min(x0 + 1, sw - 1);
            const float tx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

            const size_t i00 = (static_cast<size_t>(y0) * static_cast<size_t>(sw) + static_cast<size_t>(x0)) * 4u;
            const size_t i10 = (static_cast<size_t>(y0) * static_cast<size_t>(sw) + static_cast<size_t>(x1)) * 4u;
            const size_t i01 = (static_cast<size_t>(y1) * static_cast<size_t>(sw) + static_cast<size_t>(x0)) * 4u;
            const size_t i11 = (static_cast<size_t>(y1) * static_cast<size_t>(sw) + static_cast<size_t>(x1)) * 4u;
            const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(dw) + static_cast<size_t>(x)) * 4u;
            for (size_t c = 0; c < 4u; ++c) {
                const float top = src[i00 + c] + (src[i10 + c] - src[i00 + c]) * tx;
                const float bot = src[i01 + c] + (src[i11 + c] - src[i01 + c]) * tx;
                const float val = top + (bot - top) * ty;
                dst[o + c] = static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(val)), 0, 255));
            }
        }
    }
    return dst;
}
#endif

}  // namespace

void Renderer::set_hardware_cursor_enabled(bool enabled) {
    if (hw_cursor_allowed_ == enabled) return;
    hw_cursor_allowed_ = enabled;
    if (!enabled) {
        restore_default_cursor();
        hw_cursors_ready_ = false;
    } else if (cursors_3d_loaded_) {
        drop_cursors_3d();
        ensure_cursors_3d_loaded();
    }
}

bool Renderer::uses_hardware_cursor_3d() const noexcept {
#if defined(__EMSCRIPTEN__)
    return view_3d_active_ && hw_cursor_allowed_ && hw_cursors_ready_ && (ants_web_pointer_locked() == 0);
#else
    return view_3d_active_ && hw_cursor_allowed_ && hw_cursors_ready_;
#endif
}

void Renderer::ensure_cursors_3d_loaded() {
    if (cursors_3d_loaded_ || !backend_) return;
    cursors_3d_loaded_ = true;

    const int32_t base_px = cursor_logical_px(cursor_size_3d_);
    int32_t target_px = base_px;
#if !defined(__EMSCRIPTEN__)
    if (hw_cursor_allowed_) {
#if defined(__APPLE__)
        // On macOS, SDL_CreateColorCursor passes surface dimensions to Cocoa NSCursor
        // in logical points and the OS applies Retina scaling automatically; multiplying
        // by out_w/win_w here double-scales cursors to 2x on Retina displays.
        target_px = std::clamp(base_px, int32_t{16}, int32_t{96});
#else
        int32_t out_w = 0, out_h = 0, win_w = 0, win_h = 0;
        backend_->get_output_size(out_w, out_h);
        backend_->get_window_size(win_w, win_h);
        double dpi = (win_w > 0 && out_w > 0) ? (static_cast<double>(out_w) / static_cast<double>(win_w)) : 1.0;
#if defined(_WIN32)
        if (dpi <= 1.01 && sdl_window_ != nullptr) {
            const int display = std::max(0, sdl::window_display_index(sdl_window_));
            const float scale = sdl::display_content_scale(display);   // (SDL3's replacement for SDL_GetDisplayDPI / 96)
            if (scale > 1.0f) {
                dpi = static_cast<double>(scale);
            }
        }
#endif
        target_px = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(base_px) * std::clamp(dpi, 1.0, 2.0))), 16, 128);
#endif
    }
#else
    if (hw_cursor_allowed_) {
        target_px = std::clamp(base_px, int32_t{16}, int32_t{64});
    }
    bool web_normal_baked = false;
#endif

    for (size_t i = 0; i < kCursorTypeCount; ++i) {
        const Cursor3dDef& def = kCursor3dDefs[i];
        DecodedImage img{};
        const std::string rel = std::string("assets/ui_3d/cursors/") + def.file;
        bool ok = load_cursor_png_file(data_root_ + rel, img);
        if (!ok && !data_root_.empty()) ok = load_cursor_png_file(rel, img);
        if (!ok || img.width <= 0 || img.height <= 0) continue;

        const TextureHandle tex = backend_->create_texture_rgba(img.width, img.height, TextureAccess::Static,
                                                                img.rgba.data(), img.width * 4);
        if (tex) {
            backend_->set_texture_blend_mode(tex, BlendMode::Blend);
            backend_->set_texture_scale_mode(tex, ScaleMode::Linear);
            sw_cursors_3d_[i] = tex;
        }

        if (hw_cursor_allowed_) {
            const int32_t hx = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(def.hot_u) * static_cast<double>(target_px))), 0, target_px - 1);
            const int32_t hy = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(def.hot_v) * static_cast<double>(target_px))), 0, target_px - 1);
#if !defined(__EMSCRIPTEN__)
            std::vector<uint8_t> scaled = scale_rgba_bilinear(img.rgba.data(), img.width, img.height, target_px, target_px);
            SDL_Surface* surf = SDL_CreateSurface(target_px, target_px, SDL_PIXELFORMAT_RGBA32);
            if (surf != nullptr) {
                if (surf->pixels != nullptr && surf->pitch >= target_px * 4) {
                    const size_t row_bytes = static_cast<size_t>(target_px) * 4u;
                    auto* dst_rows = static_cast<uint8_t*>(surf->pixels);
                    for (int32_t y = 0; y < target_px; ++y) {
                        std::memcpy(dst_rows + static_cast<size_t>(y) * static_cast<size_t>(surf->pitch),
                                    scaled.data() + static_cast<size_t>(y) * row_bytes,
                                    row_bytes);
                    }
                    hw_cursors_3d_[i] = SDL_CreateColorCursor(surf, hx, hy);
                }
                SDL_DestroySurface(surf);
            }
#else
            if (img.rgba.size() >= static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4u &&
                ants_web_cursor_bake(static_cast<int>(i), img.rgba.data(),
                                     static_cast<int>(img.width), static_cast<int>(img.height),
                                     static_cast<int>(target_px), static_cast<int>(hx), static_cast<int>(hy)) != 0) {
                if (i == 0u) web_normal_baked = true;
            }
#endif
        }
    }

#if !defined(__EMSCRIPTEN__)
    hw_cursors_ready_ = hw_cursor_allowed_ && (hw_cursors_3d_[0] != nullptr);
#else
    hw_cursors_ready_ = hw_cursor_allowed_ && web_normal_baked;
#endif
}

void Renderer::set_cursor_size_3d(int slider_val) {
    const int clamped = std::clamp(slider_val, 0, 99);
    if (clamped == cursor_size_3d_) return;
    cursor_size_3d_ = clamped;
    if (!cursors_3d_loaded_) return;
    const int32_t prev_applied = hw_cursor_applied_;
    drop_cursors_3d();
    ensure_cursors_3d_loaded();
    if (prev_applied >= 0 && uses_hardware_cursor_3d()) {
        apply_hardware_cursor_3d(static_cast<CursorType>(prev_applied));
    }
}

void Renderer::drop_cursors_3d() noexcept {
    restore_default_cursor();
#if defined(__EMSCRIPTEN__)
    ants_web_cursor_clear();
#endif
    for (SDL_Cursor*& c : hw_cursors_3d_) {
        if (c != nullptr) {
            SDL_DestroyCursor(c);
            c = nullptr;
        }
    }
    for (TextureHandle& tex : sw_cursors_3d_) {
        if (tex && backend_) backend_->destroy_texture(tex);
        tex = TextureHandle{};
    }
    cursors_3d_loaded_ = false;
    hw_cursors_ready_ = false;
    hw_cursor_applied_ = -1;
}

void Renderer::apply_hardware_cursor_3d(CursorType type) {
#if defined(__EMSCRIPTEN__)
    if (!view_3d_active_ || !hw_cursor_allowed_ || !hw_cursors_ready_) return;
    if (ants_web_pointer_locked() != 0) {
        if (hw_cursor_applied_ >= 0) {
            ants_web_cursor_restore();
            hw_cursor_applied_ = -1;
        }
        return;
    }
    size_t idx = static_cast<size_t>(type);
    if (idx >= kCursorTypeCount) idx = 0;
    if (static_cast<int32_t>(idx) == hw_cursor_applied_) return;
    ants_web_cursor_apply(static_cast<int>(idx));
    hw_cursor_applied_ = static_cast<int32_t>(idx);
#else
    if (!uses_hardware_cursor_3d()) return;
    size_t idx = static_cast<size_t>(type);
    if (idx >= kCursorTypeCount) idx = 0;
    SDL_Cursor* cur = hw_cursors_3d_[idx] != nullptr ? hw_cursors_3d_[idx] : hw_cursors_3d_[0];
    if (cur == nullptr) return;
    const bool was_hidden = (SDL_ShowCursor(SDL_QUERY) != SDL_ENABLE);
    if (was_hidden) {
        SDL_ShowCursor(SDL_ENABLE);
    }
    bool win32_cursor_null = false;
#if defined(_WIN32)
    if (sdl_window_ != nullptr && SDL_GetMouseFocus() == sdl_window_ && ::GetCursor() == nullptr) {
        win32_cursor_null = true;
    }
#endif
    if (was_hidden || static_cast<int32_t>(idx) != hw_cursor_applied_ || SDL_GetCursor() != cur || win32_cursor_null) {
        SDL_SetCursor(cur);
        SDL_SetCursor(nullptr);
        hw_cursor_applied_ = static_cast<int32_t>(idx);
    }
#endif
}

void Renderer::restore_default_cursor() noexcept {
    if (hw_cursor_applied_ >= 0) {
#if defined(__EMSCRIPTEN__)
        ants_web_cursor_restore();
#else
        SDL_SetCursor(SDL_GetDefaultCursor());
        SDL_SetCursor(nullptr);
#endif
        hw_cursor_applied_ = -1;
    }
}

bool Renderer::draw_cursor_3d_texture(CursorType type, int32_t screen_x, int32_t screen_y) {
    if (!backend_) return false;
    size_t idx = static_cast<size_t>(type);
    if (idx >= kCursorTypeCount) idx = 0;
    const TextureHandle tex = sw_cursors_3d_[idx] ? sw_cursors_3d_[idx] : sw_cursors_3d_[0];
    if (!tex) return false;
    const Cursor3dDef& def = sw_cursors_3d_[idx] ? kCursor3dDefs[idx] : kCursor3dDefs[0];
    const int32_t logical_px = cursor_logical_px(cursor_size_3d_);
    int32_t win_w = 0, win_h = 0;
    backend_->get_window_size(win_w, win_h);
    double css_scale = 1.0;
    if (win_w > 0 && win_h > 0 && canvas_w_ > 0 && canvas_h_ > 0) {
        css_scale = std::min(static_cast<double>(win_w) / static_cast<double>(canvas_w_),
                             static_cast<double>(win_h) / static_cast<double>(canvas_h_));
    } else if (canvas_w_ > 0 && canvas_h_ > 0) {
        int32_t out_w = 0, out_h = 0;
        backend_->get_output_size(out_w, out_h);
        if (out_w > 0 && out_h > 0) {
            css_scale = std::min(static_cast<double>(out_w) / static_cast<double>(canvas_w_),
                                 static_cast<double>(out_h) / static_cast<double>(canvas_h_));
        }
    }
    const int32_t draw_px = std::clamp(
        static_cast<int32_t>(std::lround(static_cast<double>(logical_px) / std::max(1.0, css_scale))),
        int32_t{14}, int32_t{96});
    const int32_t hot_x = static_cast<int32_t>(std::lround(static_cast<double>(def.hot_u) * static_cast<double>(draw_px)));
    const int32_t hot_y = static_cast<int32_t>(std::lround(static_cast<double>(def.hot_v) * static_cast<double>(draw_px)));
    const SDL_Rect dst = placed(screen_x - hot_x, screen_y - hot_y, draw_px, draw_px);
    backend_->copy(tex, nullptr, &dst);
    return true;
}

void Renderer::render_software_cursor(CursorType type, int32_t screen_x, int32_t screen_y, uint32_t anim_tick, bool for_screenshot) {
    if (!backend_) return;
    ++sw_cursor_draw_count_;
    (void)anim_tick;

    // Metadata-only clients have legacy animation bounds but no cursor pixels.
    if (view_3d_active_ || (for_screenshot && archive_ && archive_->is_metadata_only())) {
#if defined(__EMSCRIPTEN__)
        // Clear any previously applied inline CSS cursor when falling back to the 3D
        // software cursor (for example during fullscreen pointer lock) so unlocking
        // immediately re-applies and fullscreen cursor hiding stays intact.
        if (hw_cursor_applied_ >= 0) {
            restore_default_cursor();
        }
#endif
        ensure_cursors_3d_loaded();
        if (draw_cursor_3d_texture(type, screen_x, screen_y)) return;
        draw_procedural_cursor_3d(*backend_, picture_, origin_, type, screen_x, screen_y);
        return;
    }

    if (!archive_ || !texture_cache_) return;

    uint32_t anim_id = 41; // c_normal
    switch (type) {
        case CursorType::Normal:      anim_id = 41; break;
        case CursorType::Select:      anim_id = 42; break;
        case CursorType::Move:        anim_id = 44; break;
        case CursorType::ThiefTarget: anim_id = 43; break;
        case CursorType::Attack:      anim_id = 33; break;
        case CursorType::ScrollN:     anim_id = 51; break;
        case CursorType::ScrollNE:    anim_id = 46; break;
        case CursorType::ScrollE:     anim_id = 45; break;
        case CursorType::ScrollSE:    anim_id = 49; break;
        case CursorType::ScrollS:     anim_id = 48; break;
        case CursorType::ScrollSW:    anim_id = 52; break;
        case CursorType::ScrollW:     anim_id = 50; break;
        case CursorType::ScrollNW:    anim_id = 47; break;
        case CursorType::Food:        anim_id = 54; break;
        default:                      anim_id = 41; break;
    }

    if (anim_id >= archive_->animation_count()) return;
    const auto& anim = archive_->get_animation(anim_id);
    if (anim.subitems.empty()) return;
    if (view_3d_active_) {
        draw_procedural_cursor_3d(*backend_, picture_, origin_, type, screen_x, screen_y);
        return;
    }

    size_t sub_idx = 0;
    if (anim.subitems.size() > 1) {
        uint32_t total_dur_ms = 0;
        for (const auto& sub : anim.subitems) {
            total_dur_ms += (sub.val3 > 0) ? sub.val3 : 100u;
        }
        if (total_dur_ms == 0) total_dur_ms = 1000;
        const uint32_t now_ms = ants::app::sdl::ticks_ms() % total_dur_ms;
        uint32_t accum = 0;
        for (size_t i = 0; i < anim.subitems.size(); ++i) {
            const uint32_t dur = (anim.subitems[i].val3 > 0) ? anim.subitems[i].val3 : 100u;
            if (now_ms < accum + dur) {
                sub_idx = i;
                break;
            }
            accum += dur;
            if (i + 1 == anim.subitems.size()) {
                sub_idx = i;
            }
        }
    }

    draw_frame_parts(anim.subitems[sub_idx], screen_x, screen_y);
}

size_t Renderer::get_anim_subitem_by_time(const ants::assets::AnimationSequence& seq, uint32_t now_ms) {
    return scene_list::looping_frame_at(seq, now_ms);
}

bool Renderer::drawn_point(const ants::sim::WorldState& world, const ants::sim::AntSnapshot& engine_ant, int32_t& x, int32_t& y) const {
    if (!health::ant_drawn(world, hud_team_id_, engine_ant)) return false;
    const AntClipPrediction pred = scene_list::predict_ant_clip(engine_ant, archive_, sub_tick_ms_);
    x = engine_ant.px + pred.dx;
    y = engine_ant.py + pred.dy;
    return true;
}

void Renderer::draw_single_ant(const SceneAnt& ant) {
    int32_t sx = 0;
    int32_t sy = 0;
    camera_.world_to_screen(ant.px, ant.py, sx, sy);
    constexpr int32_t kArtMargin = 160;
    const LayoutRect view = world_view();
    if (sx < view.x - kArtMargin || sx > view.x + view.w + kArtMargin ||
        sy < view.y - kArtMargin || sy > view.y + view.h + kArtMargin) {
        return;
    }

    if (ant.frozen) return;

    if (!view_3d_active_ && backend_ && (!archive_ || !texture_cache_ || archive_->is_metadata_only())) {
        // Headless metadata-only test stub: deterministic team-colored procedural ant marker (zero 2D CHD sprites).
        static constexpr Color4u8 kTeamColors[4] = {
            Color4u8{44, 172, 68, 255},
            Color4u8{204, 48, 48, 255},
            Color4u8{52, 112, 220, 255},
            Color4u8{34, 34, 40, 255},
        };
        const Color4u8 fill = kTeamColors[ant.player_id & 3u];
        const int32_t cx = sx + ant.pred_dx;
        const int32_t cy = sy + ant.pred_dy;
        const SDL_Rect marker = placed(cx - 8, cy - 8, 16, 16);
        backend_->fill_rect(marker, fill, BlendMode::None);
        return;
    }

    ants::sim::AntSnapshot clip_query{};
    clip_query.loco_clip = ant.loco_clip;
    clip_query.loco_mirrored = ant.loco_mirrored;
    const ants::assets::AnimationSequence* loco_seq = scene_list::ant_loco_sequence(archive_, clip_query);
    if (loco_seq && !loco_seq->subitems.empty()) {
        const size_t fi = std::min<size_t>(ant.loco_frame, loco_seq->subitems.size() - 1);
        draw_frame_parts(loco_seq->subitems[fi], sx + ant.pred_dx, sy + ant.pred_dy, ant.loco_mirrored,
                         ant_color(ant.player_id));
    }
}

void Renderer::draw_anthill_selection_brackets(int32_t cx, int32_t cy, uint32_t elapsed_ms) {
    if (archive_ && texture_cache_ && 59 < archive_->animation_count()) {
        const auto& ears_seq = archive_->get_animation(59); // hillears
        if (!ears_seq.subitems.empty()) {
            const size_t sub_idx = get_anim_subitem_by_time(ears_seq, elapsed_ms);
            draw_frame_parts(ears_seq.subitems[sub_idx], cx, cy);
            return;
        }
    }

    // Fallback: draw geometry lines around the 128x128 footprint
    if (!backend_) return;
    const int32_t w = 128;
    const int32_t h = 128;
    const int32_t x = cx - w / 2 + picture_.x;
    const int32_t y = cy - h / 2 + picture_.y;
    const Color4u8 green{50, 220, 50, 255};
    auto line = [&](int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
        backend_->draw_line(x1, y1, x2, y2, green, BlendMode::None);
    };
    const int32_t arm = 20;
    const int32_t thick = 3;

    for (int32_t t = 0; t < thick; ++t) {
        line(x + 2, y + t, x + arm, y + t);
        line(x + t, y + 2, x + t, y + arm);
    }
    line(x + 1, y + 1, x + 2, y);
    line(x, y + 2, x + 1, y + 1);

    for (int32_t t = 0; t < thick; ++t) {
        line(x + w - arm, y + t, x + w - 3, y + t);
        line(x + w - 1 - t, y + 2, x + w - 1 - t, y + arm);
    }
    line(x + w - 3, y, x + w - 2, y + 1);
    line(x + w - 2, y + 1, x + w - 1, y + 2);

    for (int32_t t = 0; t < thick; ++t) {
        line(x + 2, y + h - 1 - t, x + arm, y + h - 1 - t);
        line(x + t, y + h - arm, x + t, y + h - 3);
    }
    line(x, y + h - 3, x + 1, y + h - 2);
    line(x + 1, y + h - 2, x + 2, y + h - 1);

    for (int32_t t = 0; t < thick; ++t) {
        line(x + w - arm, y + h - 1 - t, x + w - 3, y + h - 1 - t);
        line(x + w - 1 - t, y + h - arm, x + w - 1 - t, y + h - 3);
    }
    line(x + w - 1, y + h - 3, x + w - 2, y + h - 2);
    line(x + w - 2, y + h - 2, x + w - 3, y + h - 1);
}

void Renderer::draw_score_number(int32_t amount, int32_t world_x, int32_t world_y) {
    if (view_3d_active_) {
        // 3D mode: crisp shadowed glowing gold floating score text (never 1998 CHD digit bitmaps).
        const int32_t mag = std::clamp(amount < 0 ? -amount : amount, 0, 999999);
        const std::string text = (amount >= 0 ? "+" : "-") + std::to_string(mag);
        int32_t sx = 0;
        int32_t sy = 0;
        camera_.world_to_screen(world_x + 32, world_y, sx, sy);
        const ants::assets::ColorRGBA fill = (amount >= 0)
            ? ants::assets::ColorRGBA{255, 224, 108, 255}
            : ants::assets::ColorRGBA{255, 118, 112, 255};
        const int32_t ink_h = std::clamp(static_cast<int32_t>(std::lround(15.0f * std::clamp(camera_.zoom, 0.7f, 1.5f))), 11, 22);
        if (!draw_number_text(text, sx, sy - ink_h / 2, 120, ink_h, NumberAlign::Centre, fill, true)) {
            const int32_t tw = get_text_width(text, FontSize::Px14);
            const int32_t tx = sx - tw / 2;
            const int32_t ty = sy - font_cell_height(FontSize::Px14) / 2;
            const ants::assets::ColorRGBA shadow{8, 12, 16, 235};
            draw_text(text, tx - 1, ty, shadow, FontSize::Px14);
            draw_text(text, tx + 1, ty, shadow, FontSize::Px14);
            draw_text(text, tx, ty - 1, shadow, FontSize::Px14);
            draw_text(text, tx, ty + 1, shadow, FontSize::Px14);
            draw_text(text, tx, ty, fill, FontSize::Px14);
        }
        return;
    }
    if (font_numbers()) {
        deferred_scores_.push_back(ScoreDigit{amount, world_x, world_y});
        return;
    }
    int32_t value = std::clamp(amount < 0 ? -amount : amount, 0, 999999);
    int32_t divisor = 100000;
    bool leading = true;
    bool sign_pending = true;
    int32_t x = world_x;
    while (divisor > 0) {
        const int32_t digit = value / divisor;
        value %= divisor;
        if (digit != 0 || divisor == 1) leading = false;
        if (!leading) {
            if (sign_pending) {
                draw_template_world(amount > 0 ? anim_id_plus_ : anim_id_minus_, x, world_y);
                x += 9;
                sign_pending = false;
            }
            draw_template_world(anim_id_digit_[digit], x, world_y);
        }
        divisor /= 10;
        x += 9;
    }
}

void Renderer::draw_sorted_entities(const SceneList& scene) {
    const LayoutRect view = world_view();

    for (const SceneSortEntry& entry : scene.sorted_entities) {
        switch (entry.kind) {
            case SceneSortKind::Plant: {
                if (!archive_ || !texture_cache_) break;
                const ScenePlant& p = scene.plants[entry.index];
                draw_template_world(p.anim_id, p.px, p.py);
                break;
            }
            case SceneSortKind::Ant: {
                const SceneAnt& sa = scene.ants[entry.index];
                draw_single_ant(sa);
                draw_ant_number(sa);
                break;
            }
            case SceneSortKind::Effect: {
                if (!archive_ || !texture_cache_) break;
                const SceneEffect& se = scene.effects[entry.index];
                if (se.anim_id < 0 || static_cast<size_t>(se.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(se.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(se.px, se.py, sx, sy);
                if (sx < view.x - 320 || sx > view.x + view.w + 320 ||
                    sy < view.y - 320 || sy > view.y + view.h + 320) {
                    break;
                }
                const size_t fi = std::min(se.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy);
                break;
            }
            case SceneSortKind::FlowerDropper: {
                if (!archive_ || !texture_cache_) break;
                const SceneFlowerDropper& fd = scene.flower_droppers[entry.index];
                if (fd.anim_id < 0 || static_cast<size_t>(fd.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(fd.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(fd.px, fd.py, sx, sy);
                const size_t fi = std::min(fd.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy);
                break;
            }
        }
    }
}

void Renderer::draw_scene_effects(const SceneList& scene, bool skip_3d_vfx) {
    if (view_3d_active_ && skip_3d_vfx) return;
    if (!archive_ || !texture_cache_) return;
    const LayoutRect view = world_view();
    for (const SceneSortEntry& entry : scene.sorted_entities) {
        if (entry.kind != SceneSortKind::Effect) continue;
        const SceneEffect& se = scene.effects[entry.index];
        if (skip_3d_vfx && render3d::vfx_3d_handles_effect(se.anim_name)) continue;
        if (se.anim_id < 0 || static_cast<size_t>(se.anim_id) >= archive_->animation_count()) continue;
        const auto& seq = archive_->get_animation(static_cast<uint32_t>(se.anim_id));
        if (seq.subitems.empty()) continue;
        int32_t sx = 0;
        int32_t sy = 0;
        camera_.world_to_screen(se.px, se.py, sx, sy);
        if (sx < view.x - 320 || sx > view.x + view.w + 320 ||
            sy < view.y - 320 || sy > view.y + view.h + 320) {
            continue;
        }
        const size_t fi = std::min(se.frame, seq.subitems.size() - 1);
        draw_frame_parts(seq.subitems[fi], sx, sy);
    }
}

int64_t Renderer::overlay_now_ms() const {
    return anim_clock_pin_ms_ >= 0 ? static_cast<int64_t>(anim_clock_pin_ms_) : static_cast<int64_t>(SDL_GetTicks());
}

void Renderer::draw_overlays(const SceneList& scene, bool skip_3d_vfx) {
    const LayoutRect view = world_view();

    for (const SceneOverlayEntry& entry : scene.sorted_overlays) {
        switch (entry.kind) {
            case SceneOverlayKind::Burn: {
                if (skip_3d_vfx || !archive_ || !texture_cache_) break;
                const SceneBurnOverlay& bo = scene.burn_overlays[entry.index];
                if (bo.anim_id < 0 || static_cast<size_t>(bo.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(bo.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(bo.px, bo.py, sx, sy);
                if (sx < view.x - 160 || sx > view.x + view.w + 160 ||
                    sy < view.y - 160 || sy > view.y + view.h + 160) {
                    break;
                }
                const size_t fi = std::min(bo.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy, false, ant_color(bo.player_id));
                break;
            }
            case SceneOverlayKind::SelectionMarker: {
                const SceneSelectionMarker& mk = scene.selection_markers[entry.index];
                if (skip_3d_vfx && renderer_3d_ && backend_) {
                    const auto point = renderer_3d_->ant_point(mk.ant_id, mk.px, mk.py);
                    const float margin_3d = 160.0f * std::max(1.0f, camera_.zoom);
                    if (point.x < -margin_3d || point.x > static_cast<float>(canvas_w_) + margin_3d ||
                        point.y < -margin_3d || point.y > static_cast<float>(canvas_h_) + margin_3d) break;
                    bool is_combat = false;
                    bool is_submerged = false;
                    for (const SceneAnt& sa : scene.ants) {
                        if (sa.id == mk.ant_id) {
                            is_combat = (sa.type == ants::sim::AntType::Combat);
                            is_submerged = (sa.is_swimming || sa.state == ants::sim::UnitState::Swimming);
                            break;
                        }
                    }
                    // Health-coded procedural 3D tactical corner brackets (zero 1998 CHD sprites).
                    const Color4u8 bracket_color = (mk.ears_anim_id == 61u)
                        ? Color4u8{240, 82, 90, 255}     // Critical: Vivid Crimson (#F0525A)
                        : (mk.ears_anim_id == 60u)
                            ? Color4u8{245, 184, 65, 255}  // Wounded: Warm Amber-Gold (#F5B841)
                            : Color4u8{56, 232, 136, 255}; // Healthy: Vibrant Emerald (#38E888)
                    const float cy_off = is_submerged ? SwimmerBounds::center_y : (is_combat ? -11.5f : -11.0f);
                    const float half_w = is_submerged ? SwimmerBounds::radius : (is_combat ? 21.5f : 18.5f);
                    const float half_h = is_submerged ? SwimmerBounds::radius : (is_combat ? 26.0f : 25.0f);
                    draw_modern_brackets_3d(*backend_, point,
                                            cy_off, half_w, half_h, camera_.zoom,
                                            bracket_color, Color4u8{0, 0, 0, 0}, false);
                    break;
                }
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(mk.px, mk.py, sx, sy);
                constexpr int32_t margin = 160;
                if (sx < view.x - margin || sx > view.x + view.w + margin ||
                    sy < view.y - margin || sy > view.y + view.h + margin) {
                    break;
                }
                if (!archive_ || !texture_cache_) break;
                if (mk.ears_anim_id >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(mk.ears_anim_id);
                if (seq.subitems.empty()) break;
                const size_t fi = std::min(mk.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy);
                break;
            }
            case SceneOverlayKind::HillBrackets: {
                if (!scene.has_hill_brackets || (!view_3d_active_ && !archive_)) break;
                const SceneHillBrackets& hb = scene.hill_brackets;
                if (skip_3d_vfx && renderer_3d_ && backend_) {
                    // 100% original modern tactical corner brackets for selected 3D anthills (respecting custom team color when set).
                    const size_t t = static_cast<size_t>(hud_team_id_ & 3u);
                    Color4u8 hill_core{76, 235, 152, 255};
                    if (custom_team_colors_[t].has_value()) {
                        const assets::ColorRGBA c = *custom_team_colors_[t];
                        hill_core = Color4u8{c.r, c.g, c.b, 255};
                    }
                    const Color4u8 hill_gold{244, 198, 96, 245};
                    draw_modern_brackets_3d(*backend_, renderer_3d_->ground_point(hb.px, hb.py),
                                            4.0f, 62.0f, 60.0f, camera_.zoom,
                                            hill_core, hill_gold, true);
                    break;
                }
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(hb.px, hb.py, sx, sy);
                constexpr int32_t hmargin = 128;
                if (sx >= view.x - hmargin && sx <= view.x + view.w + hmargin &&
                    sy >= view.y - hmargin && sy <= view.y + view.h + hmargin) {
                    draw_anthill_selection_brackets(sx, sy, hb.elapsed_ms);
                }
                break;
            }
            case SceneOverlayKind::Transient: {
                if (view_3d_active_ && skip_3d_vfx) break;
                if (!archive_ || !texture_cache_) break;
                const SceneTransientSprite& ts = scene.transient_sprites[entry.index];
                if (skip_3d_vfx && (ts.anim_name == "xmarks" || ts.anim_name == "XMARKS")) break;
                if (ts.anim_id < 0 || static_cast<size_t>(ts.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(ts.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(ts.px, ts.py, sx, sy);
                const size_t fi = std::min(ts.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy);
                break;
            }
            case SceneOverlayKind::ScoreBubble: {
                if (!view_3d_active_ && !font_numbers() && (!archive_ || !texture_cache_)) break;
                const SceneScoreBubble& sb = scene.score_bubbles[entry.index];
                draw_score_number(sb.amount, sb.x, sb.y);
                break;
            }
        }
    }
}

}  // namespace ants::app
