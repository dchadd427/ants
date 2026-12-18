#pragma once

// Non-blocking ring-buffered WebGL2 GPU pass timer (EXT_disjoint_timer_query_webgl2).
// Under Emscripten, probes the extension once on init, wraps the 8 main 3D passes with
// 4-frame ring-buffered TIME_ELAPSED_EXT queries (read 2-3 frames later, zero GPU stalls),
// and exposes smoothed per-pass ms via `window.antsGetGpuTimings()` and `WebGpuTimings`.
// On Desktop Native builds, every method compiles away to a zero-cost no-op.

#include <array>
#include <cstddef>
#include <cstdint>

#include "ants_app/gl_api.hpp"

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>
  #include <emscripten/html5.h>
#endif

namespace ants::app::render3d {

enum class WebGpuPass : int32_t {
    Shadow  = 0,
    Ground  = 1,
    Models  = 2,
    Sky     = 3,
    Water   = 4,
    Blended = 5,
    Vfx     = 6,
    Post    = 7,
    Hud     = 8,
    Count   = 9
};

struct WebGpuTimings {
    bool supported{false};
    bool valid{false};
    float total_ms{0.0f};
    float shadow_ms{0.0f};
    float ground_ms{0.0f};
    float models_ms{0.0f};
    float sky_ms{0.0f};
    float water_ms{0.0f};
    float blended_ms{0.0f};
    float vfx_ms{0.0f};
    float post_ms{0.0f};
    float hud_ms{0.0f};
};

#if defined(__EMSCRIPTEN__)
extern "C" {
#if defined(ANTS_DEFINE_WEB_GPU_TIMER_IMPL)

EM_JS(int, ants_web_gpu_timer_init_js, (), {
    try {
        var names = ['shadow', 'ground', 'models', 'sky', 'water', 'blended', 'vfx', 'post', 'hud'];
        var emptyResult = function (supported) {
            return {
                supported: !!supported,
                valid: false,
                total_ms: 0,
                passes: { shadow: 0, ground: 0, models: 0, sky: 0, water: 0, blended: 0, vfx: 0, post: 0, hud: 0 }
            };
        };
        var gl = null;
        if (typeof GL !== 'undefined' && GL && GL.currentContext && GL.currentContext.GLctx) {
            gl = GL.currentContext.GLctx;
        } else if (typeof Module !== 'undefined' && Module && Module.ctx) {
            gl = Module.ctx;
        }
        var ext = (gl && typeof gl.getExtension === 'function') ? gl.getExtension('EXT_disjoint_timer_query_webgl2') : null;
        var st = {
            gl: gl,
            ext: ext,
            supported: !!(gl && ext && typeof gl.createQuery === 'function' && typeof gl.beginQuery === 'function'),
            valid: false,
            ringSize: 4,
            passCount: 9,
            names: names,
            slots: [],
            writeIdx: 0,
            recording: false,
            activePass: -1,
            hasSample: false,
            smoothed: [0, 0, 0, 0, 0, 0, 0, 0, 0],
            totalMs: 0
        };
        if (st.supported) {
            for (var s = 0; s < st.ringSize; s++) {
                var queries = [];
                var used = [];
                for (var p = 0; p < st.passCount; p++) {
                    var q = gl.createQuery();
                    if (!q) { st.supported = false; break; }
                    queries.push(q);
                    used.push(false);
                }
                if (!st.supported) break;
                st.slots.push({ queries: queries, used: used, submitted: false });
            }
            if (!st.supported) {
                for (var si = 0; si < st.slots.length; si++) {
                    for (var pi = 0; pi < st.slots[si].queries.length; pi++) {
                        try { gl.deleteQuery(st.slots[si].queries[pi]); } catch (e) {}
                    }
                }
                st.slots = [];
            }
        }
        if (typeof window !== 'undefined') {
            window.__antsGpuTimer = st;
            window.antsGetGpuTimings = function () {
                var cur = window.__antsGpuTimer;
                if (!cur || !cur.supported) return emptyResult(false);
                var r = function (v) { return Math.round(v * 1000) / 1000; };
                return {
                    supported: true,
                    valid: !!cur.valid,
                    total_ms: r(cur.totalMs),
                    passes: {
                        shadow: r(cur.smoothed[0]),
                        ground: r(cur.smoothed[1]),
                        models: r(cur.smoothed[2]),
                        sky: r(cur.smoothed[3]),
                        water: r(cur.smoothed[4]),
                        blended: r(cur.smoothed[5]),
                        vfx: r(cur.smoothed[6]),
                        post: r(cur.smoothed[7]),
                        hud: r(cur.smoothed[8])
                    }
                };
            };
        }
        return st.supported ? 1 : 0;
    } catch (e) {
        return 0;
    }
});

EM_JS(void, ants_web_gpu_timer_shutdown_js, (), {
    try {
        if (typeof window === 'undefined' || !window.__antsGpuTimer) return;
        var st = window.__antsGpuTimer;
        if (st.gl && st.slots) {
            if (st.activePass >= 0 && st.ext) {
                try { st.gl.endQuery(st.ext.TIME_ELAPSED_EXT); } catch (e) {}
            }
            for (var s = 0; s < st.slots.length; s++) {
                var qs = st.slots[s].queries || [];
                for (var p = 0; p < qs.length; p++) {
                    try { st.gl.deleteQuery(qs[p]); } catch (e) {}
                }
            }
        }
        st.slots = [];
        st.supported = false;
        st.valid = false;
        st.recording = false;
        st.activePass = -1;
    } catch (e) {}
});

EM_JS(int, ants_web_gpu_timer_begin_frame_js, (), {
    try {
        if (typeof window === 'undefined' || !window.__antsGpuTimer) return 0;
        var st = window.__antsGpuTimer;
        if (!st.supported || !st.gl || !st.ext) return 0;
        var gl = st.gl;
        var ext = st.ext;
        var disjoint = !!gl.getParameter(ext.GPU_DISJOINT_EXT);
        for (var s = 0; s < st.slots.length; s++) {
            var slot = st.slots[s];
            if (!slot.submitted) continue;
            var allReady = true;
            for (var p = 0; p < st.passCount; p++) {
                if (!slot.used[p]) continue;
                if (!gl.getQueryParameter(slot.queries[p], gl.QUERY_RESULT_AVAILABLE)) {
                    allReady = false;
                    break;
                }
            }
            if (!allReady) continue;
            if (!disjoint) {
                var alpha = st.hasSample ? 0.15 : 1.0;
                var total = 0;
                for (var i = 0; i < st.passCount; i++) {
                    var ms = 0;
                    if (slot.used[i]) {
                        var ns = gl.getQueryParameter(slot.queries[i], gl.QUERY_RESULT);
                        if (typeof ns === 'number' && isFinite(ns) && ns >= 0) ms = ns * 1e-6;
                    }
                    st.smoothed[i] = st.smoothed[i] * (1.0 - alpha) + ms * alpha;
                    total += st.smoothed[i];
                }
                st.totalMs = total;
                st.hasSample = true;
                st.valid = true;
            }
            slot.submitted = false;
        }
        var nextIdx = (st.writeIdx + 1) % st.ringSize;
        var nextSlot = st.slots[nextIdx];
        if (!nextSlot || nextSlot.submitted) {
            st.recording = false;
            st.activePass = -1;
            return st.valid ? 1 : 0;
        }
        st.writeIdx = nextIdx;
        for (var k = 0; k < st.passCount; k++) nextSlot.used[k] = false;
        st.recording = true;
        st.activePass = -1;
        return st.valid ? 1 : 0;
    } catch (e) {
        return 0;
    }
});

EM_JS(void, ants_web_gpu_timer_begin_pass_js, (int pass_idx), {
    try {
        if (typeof window === 'undefined' || !window.__antsGpuTimer) return;
        var st = window.__antsGpuTimer;
        if (!st.recording || st.activePass >= 0 || pass_idx < 0 || pass_idx >= st.passCount) return;
        var slot = st.slots[st.writeIdx];
        if (!slot) return;
        st.gl.beginQuery(st.ext.TIME_ELAPSED_EXT, slot.queries[pass_idx]);
        slot.used[pass_idx] = true;
        st.activePass = pass_idx;
    } catch (e) {}
});

EM_JS(void, ants_web_gpu_timer_end_pass_js, (int pass_idx), {
    try {
        if (typeof window === 'undefined' || !window.__antsGpuTimer) return;
        var st = window.__antsGpuTimer;
        if (!st.recording || st.activePass !== pass_idx) return;
        st.gl.endQuery(st.ext.TIME_ELAPSED_EXT);
        st.activePass = -1;
    } catch (e) {}
});

EM_JS(void, ants_web_gpu_timer_end_frame_js, (), {
    try {
        if (typeof window === 'undefined' || !window.__antsGpuTimer) return;
        var st = window.__antsGpuTimer;
        if (!st.recording) return;
        if (st.activePass >= 0) {
            st.gl.endQuery(st.ext.TIME_ELAPSED_EXT);
            st.activePass = -1;
        }
        var slot = st.slots[st.writeIdx];
        if (slot) {
            var anyUsed = false;
            for (var p = 0; p < st.passCount; p++) {
                if (slot.used[p]) { anyUsed = true; break; }
            }
            slot.submitted = anyUsed;
        }
        st.recording = false;
    } catch (e) {}
});

EM_JS(double, ants_web_gpu_timer_read_pass_js, (int pass_idx), {
    try {
        if (typeof window === 'undefined' || !window.__antsGpuTimer) return 0.0;
        var st = window.__antsGpuTimer;
        if (!st.valid || pass_idx < 0 || pass_idx >= st.passCount) return 0.0;
        return st.smoothed[pass_idx] || 0.0;
    } catch (e) {
        return 0.0;
    }
});

#else
int ants_web_gpu_timer_init_js();
void ants_web_gpu_timer_shutdown_js();
int ants_web_gpu_timer_begin_frame_js();
void ants_web_gpu_timer_begin_pass_js(int pass_idx);
void ants_web_gpu_timer_end_pass_js(int pass_idx);
void ants_web_gpu_timer_end_frame_js();
double ants_web_gpu_timer_read_pass_js(int pass_idx);
#endif
}  // extern "C"
#endif

class WebGpuTimerRing {
public:
    void init() noexcept {
#if defined(__EMSCRIPTEN__)
        shutdown();
        const EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_get_current_context();
        if (ctx > 0) {
            (void)emscripten_webgl_enable_extension(ctx, "EXT_disjoint_timer_query_webgl2");
        }
        timings_ = WebGpuTimings{};
        timings_.supported = (ants_web_gpu_timer_init_js() != 0);
#else
        shutdown();
        if (!gl::query_timer_supported()) return;
        for (Slot& s : slots_) {
            gl::gen_queries(kNativePasses, s.queries);
            for (int p = 0; p < kNativePasses; ++p) {
                if (s.queries[p] == 0u) { shutdown(); return; }
            }
        }
        have_queries_ = true;
        timings_.supported = true;
#endif
    }

    void shutdown() noexcept {
#if defined(__EMSCRIPTEN__)
        ants_web_gpu_timer_shutdown_js();
        timings_ = WebGpuTimings{};
#else
        if (have_queries_) {
            if (active_pass_ >= 0) gl::end_query(gl::kTimeElapsed);
            for (Slot& s : slots_) gl::delete_queries(kNativePasses, s.queries);
        }
        slots_ = {};
        have_queries_ = false;
        recording_ = false;
        active_pass_ = -1;
        has_sample_ = false;
        smoothed_ = {};
        timings_ = WebGpuTimings{};
#endif
    }

    void set_enabled(bool enabled) noexcept { enabled_ = enabled; }
    bool enabled() const noexcept { return enabled_; }

    void begin_frame() noexcept {
#if !defined(__EMSCRIPTEN__)
        if (!enabled_ || !have_queries_) return;
        if (recording_) return;  // already begun this frame (shadow pass starts it before the main pass)
        // Harvest finished slots (results arrive 2-3 frames late, so this never stalls the GPU).
        for (Slot& s : slots_) {
            if (!s.submitted) continue;
            bool ready = true;
            for (int p = 0; p < kNativePasses && ready; ++p) {
                if (!s.used[static_cast<size_t>(p)]) continue;
                gl::GLuint avail = 0u;
                gl::get_query_objectuiv(s.queries[p], gl::kQueryResultAvailable, &avail);
                ready = (avail != 0u);
            }
            if (!ready) continue;
            const float alpha = has_sample_ ? 0.10f : 1.0f;
            for (int p = 0; p < kNativePasses; ++p) {
                float ms = 0.0f;
                if (s.used[static_cast<size_t>(p)]) {
                    uint64_t ns = 0u;
                    gl::get_query_objectui64v(s.queries[p], gl::kQueryResult, &ns);
                    ms = static_cast<float>(static_cast<double>(ns) * 1e-6);
                }
                float& sm = smoothed_[static_cast<size_t>(p)];
                sm = sm * (1.0f - alpha) + ms * alpha;
            }
            s.submitted = false;
            has_sample_ = true;
        }
        if (has_sample_) {
            timings_.valid = true;
            timings_.shadow_ms  = smoothed_[0];
            timings_.ground_ms  = smoothed_[1];
            timings_.models_ms  = smoothed_[2];
            timings_.sky_ms     = smoothed_[3];
            timings_.water_ms   = smoothed_[4];
            timings_.blended_ms = smoothed_[5];
            timings_.vfx_ms     = smoothed_[6];
            timings_.post_ms    = smoothed_[7];
            timings_.hud_ms     = smoothed_[8];
            timings_.total_ms   = timings_.shadow_ms + timings_.ground_ms + timings_.models_ms + timings_.sky_ms +
                                  timings_.water_ms + timings_.blended_ms + timings_.vfx_ms + timings_.post_ms +
                                  timings_.hud_ms;
        }
        const size_t next = (write_idx_ + 1u) % slots_.size();
        if (slots_[next].submitted) return;  // GPU still behind: skip timing this frame
        write_idx_ = next;
        slots_[write_idx_].used = {};
        recording_ = true;
        active_pass_ = -1;
        return;
#endif
#if defined(__EMSCRIPTEN__)
        if (!enabled_ || !timings_.supported) return;
        const bool valid = (ants_web_gpu_timer_begin_frame_js() != 0);
        timings_.valid = valid;
        if (valid) {
            timings_.shadow_ms  = static_cast<float>(ants_web_gpu_timer_read_pass_js(0));
            timings_.ground_ms  = static_cast<float>(ants_web_gpu_timer_read_pass_js(1));
            timings_.models_ms  = static_cast<float>(ants_web_gpu_timer_read_pass_js(2));
            timings_.sky_ms     = static_cast<float>(ants_web_gpu_timer_read_pass_js(3));
            timings_.water_ms   = static_cast<float>(ants_web_gpu_timer_read_pass_js(4));
            timings_.blended_ms = static_cast<float>(ants_web_gpu_timer_read_pass_js(5));
            timings_.vfx_ms     = static_cast<float>(ants_web_gpu_timer_read_pass_js(6));
            timings_.post_ms    = static_cast<float>(ants_web_gpu_timer_read_pass_js(7));
            timings_.hud_ms     = static_cast<float>(ants_web_gpu_timer_read_pass_js(8));
            timings_.total_ms   = timings_.shadow_ms + timings_.ground_ms + timings_.models_ms +
                                  timings_.sky_ms + timings_.water_ms + timings_.blended_ms +
                                  timings_.vfx_ms + timings_.post_ms + timings_.hud_ms;
        }
#endif
    }

    void begin_pass(WebGpuPass pass) noexcept {
#if defined(__EMSCRIPTEN__)
        if (enabled_ && timings_.supported) ants_web_gpu_timer_begin_pass_js(static_cast<int>(pass));
#else
        if (!enabled_ || !recording_ || active_pass_ >= 0) return;
        const int idx = static_cast<int>(pass);
        if (idx < 0 || idx >= kNativePasses) return;
        Slot& s = slots_[write_idx_];
        if (s.used[static_cast<size_t>(idx)]) return;  // a pass may only be timed once per frame (queries cannot be re-begun)
        gl::begin_query(gl::kTimeElapsed, s.queries[idx]);
        s.used[static_cast<size_t>(idx)] = true;
        active_pass_ = idx;
#endif
    }

    void end_pass(WebGpuPass pass) noexcept {
#if defined(__EMSCRIPTEN__)
        if (enabled_ && timings_.supported) ants_web_gpu_timer_end_pass_js(static_cast<int>(pass));
#else
        if (!recording_ || active_pass_ != static_cast<int>(pass)) return;
        gl::end_query(gl::kTimeElapsed);
        active_pass_ = -1;
#endif
    }

    void end_frame() noexcept {
#if defined(__EMSCRIPTEN__)
        if (enabled_ && timings_.supported) ants_web_gpu_timer_end_frame_js();
#else
        if (!recording_) return;
        if (active_pass_ >= 0) {
            gl::end_query(gl::kTimeElapsed);
            active_pass_ = -1;
        }
        Slot& s = slots_[write_idx_];
        bool any = false;
        for (bool u : s.used) any = any || u;
        s.submitted = any;
        recording_ = false;
#endif
    }

    const WebGpuTimings& timings() const noexcept { return timings_; }

private:
    WebGpuTimings timings_{};
    bool enabled_{false};
#if !defined(__EMSCRIPTEN__)
    static constexpr int kNativePasses = static_cast<int>(WebGpuPass::Count);
    struct Slot {
        gl::GLuint queries[kNativePasses]{};
        std::array<bool, static_cast<size_t>(kNativePasses)> used{};
        bool submitted{false};
    };
    std::array<Slot, 4> slots_{};
    std::array<float, static_cast<size_t>(kNativePasses)> smoothed_{};
    size_t write_idx_{0};
    int active_pass_{-1};
    bool recording_{false};
    bool have_queries_{false};
    bool has_sample_{false};
#endif
};

class WebGpuPassScope {
public:
    WebGpuPassScope(WebGpuTimerRing& ring, WebGpuPass pass) noexcept : ring_(ring), pass_(pass) {
        ring_.begin_pass(pass_);
    }
    ~WebGpuPassScope() {
        ring_.end_pass(pass_);
    }
    WebGpuPassScope(const WebGpuPassScope&) = delete;
    WebGpuPassScope& operator=(const WebGpuPassScope&) = delete;

private:
    WebGpuTimerRing& ring_;
    WebGpuPass pass_;
};

}  // namespace ants::app::render3d
