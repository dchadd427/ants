# Repository layout

## Build, launch and test commands

Edit the implementations under `scripts/`. The original commands forward arguments and exit status for existing checkouts, CI integrations and developer shortcuts.

| Implementation | Compatibility entry point |
| --- | --- |
| `scripts/build_web.sh` | `./build_web.sh` |
| `scripts/build_site.sh` | `./build_site.sh` |
| `scripts/run_tests.sh` and `scripts/run_tests.bat` | `./run_tests.sh` and `run_tests.bat` |
| `scripts/start_game.sh` and `scripts/start_game.bat` | `./start_game.sh` and `start_game.bat` |
| `scripts/web_check.sh` | `ci/web_check.sh` |

Run the web checks from the repository root. The site build runs the public web build before copying the lobby. Tests that inspect or mutate scripts target the implementations. The launcher's dry-run suite also exercises the forwarding path.

## Shared lobby

The renderer loads the profile image, mobile navigation, desktop handoff and updater factories before `app.js`. Each instance uses the lobby's state and callbacks. Keep new assets in the same order in `renderer/index.html`, with compact room overrides immediately after the base styles. Check the dev stack route list, site build and Docker image when adding a file. Electron packages the renderer directory and loads cloud settings through `src/cloud_settings.js`.

Run `npm test` in `electron-client/` and the site build fixture in `tests/scripts/test_web_build_site.py` to check both paths.

## Legacy data audit

- All six `Original-Ants/Maps/*.LVL` files match their `assets/maps/` copies byte for byte. The level crop fixtures, web build tests and 3D smoke suite still use the original paths.
- The standalone `asset_catalog/` viewer and metadata remain inputs to repository checks. The hub presence fixtures include the viewer, and the Docker build excludes the catalog. Removing those files would also remove an existing entry point.
- The `ci/` directory retains the forwarding script for existing callers.

## 3D smoke coverage

The `test_gl3d_smoke` executable links the CPU and model checks in `test_gl3d_smoke_cpu.cpp` with the hidden-window rendering and benchmark cases in `test_gl3d_smoke.cpp`. Both report through the same counters. Run CTest with `-R test_gl3d_smoke` or pass `--require-gl` directly to the executable to require a real graphics context.

## Cleanup verification against 093d3cc9f

The Windows and Linux Release builds completed with warnings treated as errors. Both passed CTest and the required OpenGL run with generated model packs. The Electron suite, browser resize fixture, launcher checks, version and hygiene checks, and LF-normalized mutant specifications passed.

The web and hub run exposed two outdated assumptions about build script discovery and the history redirect. Both checks passed after correction. The large-map timing check passed in isolation. Eight other failures reproduced on the unchanged base across moderation frames, the admin ban mutation, dropdown styling, search metadata and the local web configuration. The cleanup preserves those behaviors and assertions.
