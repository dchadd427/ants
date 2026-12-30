# Installing Ants on the web

The lobby at / and the game at /play (including join links) share the root manifest and worker. Docker builds the lobby from electron-client/renderer/index.html and the game from web/shell.html. The standalone launch opens the lobby.

## Browser behavior

- In a secure browser context, look for Install Web App beside the desktop download when the browser offers installation. At intermediate widths check the players sidebar footer. On phones open the navigation drawer.
- Each browser prompt is usable once. Dismissal hides the button until a new prompt arrives. Installation or standalone display hides the controls. Safari on iOS shows Share and Add to Home Screen instructions.
- The file protocol, Electron user agent and desktop bridges bypass registration and install controls. Browser registration failures leave gameplay available.
- The worker forwards same-origin GET requests without a Cache Storage layer. HTTP cache policies still apply. Writes, range requests and other origins follow browser defaults. Offline play is unsupported.

## Icons and verification

The icon generator in tools/generate_web_3d_art.py uses the same 512px transparent RGBA source as Electron and the favicons. Full-bleed icons (`icon-192.png` and `icon-512.png`, `"purpose": "any"`) preserve transparent RGBA pixels with zero background fill. Only the maskable icons (`icon-maskable-192.png` and `icon-maskable-512.png`, `"purpose": "maskable"`) composite onto opaque `#070b10` at 77% of the source width so the diagonal star tips fit within Android's safe circle of radius 40% of the output width. A pixel check found all non-background pixel centers within 39.1% for both maskable sizes.

Run npm test from electron-client. The PWA tests exercise the manifest, PNG dimensions, browser guards, prompt lifecycle and worker forwarding. The public build fixture includes both shared renderer scripts and verifies the packaged files. The nginx header test requests the manifest and worker from a running nginx instance and checks revalidation, MIME types and scope.

For device verification, install from the lobby on Android, check the circular launcher icon for a solid edge, and open the standalone app. On iOS use Safari's Share menu. After a deploy, reload and verify the game updates without clearing site data.
