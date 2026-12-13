# Contributing to Ants (1998) Remake

Thank you for your interest in contributing! This project is a deterministic C++17 remake of the 1998 real-time strategy game **Ants**, targeting desktop (Windows, macOS, Linux), browser (Emscripten/WebGL2), the Electron desktop hub (`electron-client/`), and the self-hostable multiplayer stack (`ants_server`, `hub/`, `imgconv/`).

## Prerequisites and Building

- **C++17 compiler**, **CMake** (3.16+ on macOS/Linux, 3.21+ on Windows), **SDL2**, and **SDL2_ttf**.
- **Python 3** (standard library for most checks; `pyyaml`, `pillow`, and `numpy` for full workflow/image/3D asset tests) and **Node.js** (for browser-script checks and `electron-client/`).
- Build and launch locally:

```bash
./start_game.sh          # macOS / Linux (or start_game.bat on Windows)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DANTS_WERROR=ON
cmake --build build -j8
```

See [docs/BUILD_AND_RUN.md](docs/BUILD_AND_RUN.md) for platform details, sanitizer builds (`-DENABLE_ASAN=ON`), and local Emscripten builds (`./build_web.sh`).

## Running Tests

Run the quick tier before opening or updating a pull request:

```bash
./run_tests.sh --fast    # fast C++ suites, tool self-tests, hygiene, version & Python checks
```

Other useful commands:

```bash
./run_tests.sh                                  # full test suite
./run_tests.sh --asan                           # AddressSanitizer + UBSan (local only; CI has no sanitizer job)
python3 tools/check_hygiene.py                  # size limits, doc links/anchors, American spelling, hygiene
python3 tools/check_version_consistency.py      # VERSION, CHANGELOG.md, and README.md agreement
python3 tools/mutate.py tests/data/<spec>.json --keep-going --jobs 1  # mutation checks
```

For Electron hub changes, also run `cd electron-client && npm test`. See [docs/TESTING.md](docs/TESTING.md) for the full suite table and CI checks.

## Code Quality and Project Standards

- **Zero compiler warnings:** CI builds with `-DANTS_WERROR=ON` (`-Werror` on GCC/Clang, `/WX` on MSVC). Ensure your changes compile cleanly without warnings.
- **Never weaken or disable tests:** Keep a 100% pass rate across every suite. Add regression tests alongside bug fixes and new behavior in the test file for that topic.
- **American English:** Use American spelling (`color`, not the British spelling) in code, comments, and documentation. `tools/check_hygiene.py` enforces this across tracked text files.
- **Simulation determinism and fidelity:** The 20 Hz simulation (`src/ants_sim/`) is lock-step deterministic across platforms. Do not guess at original 1998 timings or mechanics — verify against documented behavior in [docs/GAME_REVERSE_ENGINEERING.md](docs/GAME_REVERSE_ENGINEERING.md).
- **Bots stay virtual clients:** Computer players live strictly in `ants_ai` (`src/ants_ai/`, `include/ants_ai/`), use the public player command interface, and never alter simulation rules or golden hashes (see [docs/BOTS.md](docs/BOTS.md)).
- **Web cache revalidation:** Web assets (`.html`, `.js`, `.css`, `.wasm`, `.data`) are served with `Cache-Control: no-cache, must-revalidate`. Keep the web build (`build_web.sh` and `Dockerfile`) in sync with engine and asset changes.
- **File size hygiene:** Keep documents focused (target <= 75 KB; split by topic rather than trimming) and code files modular (see `tools/size_limits.py`).

## What Never Goes in the Repository

- **No original executable or disassembly dumps:** Never commit `Original-Ants/Ants.exe`, `docs/legacy/Ants.exe.c`, function maps, string dumps, disassembly listings, or commercial fonts (`framd.ttf`). See [docs/ORIGINAL_PROGRAM.md](docs/ORIGINAL_PROGRAM.md).
- **Never edit shipped maps:** Do not modify files in `Original-Ants/Maps/` or `Community-Maps/` (enforced by `tools/library_guard.hpp` and `tools/library_guard.py`). Tools always write to new output paths.
- **No secrets or local runtime state:** Never commit `.env` files, keys, certificates, `control-secret`, or local SQLite `.db` files.

## Versioning and Pull Requests

1. Work on a feature or bugfix branch — never commit directly to `main`.
2. Keep pull requests focused and concise, with a clear description of what changed and how it was tested.
3. All GitHub-hosted CI checks (**Quick tier**, **Linux (GCC)**, **macOS (Apple clang)**, **Windows (MSVC 2022)**, **Windows (MSVC 2026)**, **Web (Emscripten)**, and **Docker images**) must pass before merging.
4. `VERSION` is the single source of truth for the release version (`MAJOR.MINOR.PATCH`), kept in sync with the top release heading of [CHANGELOG.md](CHANGELOG.md) and the version line in [README.md](README.md). Protocol-breaking changes increment the network protocol version in [docs/NETWORK_PORT.md](docs/NETWORK_PORT.md).

## Security

To report a security vulnerability privately, follow [SECURITY.md](SECURITY.md) rather than opening a public issue.
