# Electron Launch Splash Screen

When launching a match, live spectate stream, replay, or interactive tutorial from the Electron desktop client (`electron-client/`), the main process displays a lightweight, frameless, non-focus-stealing **Ants & Uncles** launch splash window while assets/streams are prepared and the native 3D game binary (`ants`) initializes.

## Components

- `electron-client/src/launch_splash.js`: `createLaunchSplashController` manages the splash `BrowserWindow` lifecycle, display centering (`displayIndex`), progress/status updates, smooth ready fade-out, fallback/safety timers, and clean dismissal on errors or process exit.
- `electron-client/src/launch_splash_preload.js`: Sandboxed preload exposing only `window.antsLaunchSplash.onUpdate`.
- `electron-client/renderer/launch_splash.html`, `launch_splash.css`, `launch_splash.js`: Strict-CSP branded splash UI displaying the Ants & Uncles logo (`assets/ui_3d/ants_logo.png`), mode badge, formatted map name, progress bar, and live status text.
- `electron-client/main.js`: Integrates the splash controller into `launchGame()` and cleans up on `before-quit` / `will-quit`.
- `electron-client/renderer/app.js`: Tracks `state.gameLaunching` from `game:status` (`launching` / `launch-aborted` / `running` / `exited` / `error`) to update the launch status badge and prevent duplicate launch clicks.

## Lifecycle & Dismissal

1. **Show After First Paint & Edge-to-Edge Fill (`#479`)**: Creates the splash `BrowserWindow` hidden (`show: false`, `frame: false`, `thickFrame: false`, `useContentSize: true`, `roundedCorners: false`, `hasShadow: false`, `zoomFactor: 1`, `paintWhenInitiallyHidden: true`, `backgroundThrottling: false`) so Windows DWM never flashes an unpainted `#080d14` black rectangle or adds a non-client `WS_THICKFRAME` outer border around the `100vw x 100vh` (`inset: 0`) splash surface, reveals it non-focusingly via `win.showInactive()` on `ready-to-show` (with a `48ms` `did-finish-load` fallback), and awaits `waitForFirstPaint()` before spawning `ants` and auto-minimizing `mainWindow`. Displays initial mode, formatted map name, animated shimmer progress bar, and `"Starting <Map>..."` status (`"Starting <Map> live stream..."` for spectate, `"Loading <Map> replay..."` for replays), centered on the configured `displayIndex` monitor with `focusable: false` and `alwaysOnTop: true`.
2. **Progress Updates**: Advances through pre-spawn phases (`"Preparing map..."`, `"Connecting..."`, `"Launching match..."`).
3. **Hide on Ready**: Dismisses with a smooth 320ms fade-out as soon as the native binary emits `[ANTS_WINDOW_READY]` on stderr, or after the ready-handoff fallback timer (`2600ms` post-spawn), with a hard `12000ms` safety timeout so it can never remain stuck.
4. **Hide on Error / Exit**: Immediately destroys the splash window and cancels all timers on any pre-spawn failure, child `error`, or child `exit`, restoring the main window cleanly.

## Tests

Run `node --test tests/launch_splash.test.js` inside `electron-client/` to verify helper formatting, show/update/fade-out-on-ready, fallback & max timeout dismissal, error/exit recovery, renderer DOM behavior, and `main.js` IPC integration.
