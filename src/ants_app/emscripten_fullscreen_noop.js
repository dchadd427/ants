// Emscripten JS library override (linked via --js-library in src/ants_app/CMakeLists.txt).
//
// On web builds, web/player_viewport.js owns 100% of Fullscreen on #game-stage so the HUD,
// settings panel, countdown button, and touch overlays remain visible inside fullscreen.
// SDL3's Emscripten backend (SDL_video.c SDL_OnWindowShown -> ApplyWindowFlags ->
// SDL_SetWindowFullscreen -> Emscripten_SetWindowFullscreen) unconditionally calls:
//   - emscripten_exit_fullscreen() whenever SDL_EVENT_WINDOW_SHOWN fires with no
//     SDL_WINDOW_FULLSCREEN pending flag (window creation during WASM startup and
//     visibilitychange hidden -> visible), kicking an already-fullscreen #game-stage out.
//   - emscripten_request_fullscreen_strategy("#canvas", 1, &strategy) when restoring a
//     pending fullscreen flag after visibilitychange, queuing a deferred #canvas fullscreen
//     request that hijacks fullscreen away from #game-stage on the next user click.
//
// Neutralize those HTML5 library calls while leaving Emscripten_HandleFullscreenChange intact
// (SDL still tracks SDL_WINDOW_FULLSCREEN so Emscripten_HandleResize stays out of the page's
// layoutBox() sizing). Zero production C++ files in src/ call these Emscripten APIs directly.
addToLibrary({
    emscripten_exit_fullscreen__deps: [],
    emscripten_exit_fullscreen: function () {
        return 0; // EMSCRIPTEN_RESULT_SUCCESS: keep page-owned #game-stage fullscreen intact
    },
    emscripten_request_fullscreen__deps: [],
    emscripten_request_fullscreen: function () {
        return -1; // EMSCRIPTEN_RESULT_NOT_SUPPORTED: never hijack #canvas fullscreen
    },
    emscripten_request_fullscreen_strategy__deps: [],
    emscripten_request_fullscreen_strategy: function () {
        return -1; // EMSCRIPTEN_RESULT_NOT_SUPPORTED: never hijack #canvas or queue deferred requests
    },
});
