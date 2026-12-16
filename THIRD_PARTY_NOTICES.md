# Third-party notices

This file lists the third-party code and fonts that are inside this repository or that the build downloads or links, and where the licence
text of each one can be found. This project's own source code and documents are under the MIT License (`LICENSE`). The original 1998 game's
artwork, sounds, music and maps are not covered by it: they belong to their copyright holders (see the next section).

## The original game's data (not this project's, to be replaced over time)

- Where: the original game's audio (`assets/audio/sfx/*.wav`, `assets/audio/music/*.mp3`, `assets/audio/midi/*.MID`), map layout files (`Original-Ants/Maps/*.LVL` and `assets/maps/*.LVL`), pixel-free animation metadata (`assets/metadata/anim_meta.bin`), and the data bundle that the web build packs from `assets/`. The legacy `.chd` visual archive (`Original-Ants/ants.chd`) and all 2D sprite assets have been permanently retired and removed from the repository; only audio and level layouts remain.
  The font files `LibreFranklin-Medium.ttf`, `LibreFranklin-Black.ttf` and `LibreFranklin-OFL.txt` in `assets/fonts/` are not
  from the original game (see Libre Franklin below).
- What: the data of the 1998 game *Ants*. This project is a reverse-engineered remake; it does not own the original and cannot license it.
- Not here: the original game's program (`Ants.exe`) and its decompilation are not part of the repository. They are local references for the
  reverse engineering: an owner of the original game keeps a copy at `Original-Ants/Ants.exe` (and `docs/legacy/Ants.exe.c`), which `.gitignore`
  keeps out of every commit; the tests do not need them (see `docs/ORIGINAL_PROGRAM.md`).
- Why the data is here: so that the remake can run and so that its tests can compare it with the original. Replacing the original artwork with open
  material is planned as a separate, later project.
- Legacy 2D derived artwork: the legacy `.chd` archive, standalone extracted 1998 sprites, duplicate catalog sounds, and legacy 2D atlas/preview tools have all been removed from the repository; the 3D UI (`assets/ui_3d/`), `web/front/` artwork, 3D models (`assets/models_3d/`), and 3D Map Maker atlas (`assets/ui_3d/mapmaker_atlas_3d/`) are this project's own original work.
- Rights holders: if you hold rights to something here and want it removed, open an issue at the project's repository and it will be taken out.

## Included in the repository

### dr_mp3 (MP3 decoder)

- Where: `include/ants_app/dr_mp3.h` (a single-file library, compiled into `src/ants_app/audio_mixer.cpp`).
- What: dr_mp3 v0.7.4 by David Reid, <https://github.com/mackron/dr_libs>. It is based on minimp3 (<https://github.com/lieff/minimp3>).
- Licence: dr_mp3 is available under a choice of the public domain (Unlicense) or MIT No Attribution (MIT-0). The full text of both is at the end
  of `include/ants_app/dr_mp3.h`. The note about minimp3 (dedicated to the public domain, CC0 1.0) is the last comment of the same file.

### Mbed TLS (TLS and X.509 library)

- Where: `third_party/mbedtls/` (a subset of the release, unchanged: `README.md` there names the version, the source, the hash and the files). Built as the static library `ants_mbedtls` and linked by the game, the network library and the tests (not by the web build, which has the browser's TLS).
- What: Mbed TLS 4.1.2 with TF-PSA-Crypto, <https://github.com/Mbed-TLS/mbedtls>, by the Mbed TLS Contributors (Trusted Firmware project).
- Licence: Apache License 2.0 (this project uses the Apache-2.0 option of the dual licence "Apache-2.0 OR GPL-2.0-or-later"). The full text is in `third_party/mbedtls/LICENSE`.

### cgltf (glTF 2.0 parser)

- Where: `third_party/cgltf/` (`cgltf.h` and `LICENSE`, unmodified from upstream tag `v1.14`, with wrapper `cgltf_impl.c` and `CMakeLists.txt`). Built as the static library `ants_cgltf` with isolated warnings.
- What: cgltf v1.14 by Johannes Kuhlmann, <https://github.com/jkuhlmann/cgltf>.
- License: MIT License. The full text is in `third_party/cgltf/LICENSE`.

### SQLite (database library)

- Where: `third_party/sqlite/` (`sqlite3.c` and `sqlite3.h`, the official amalgamation, unchanged; `README.md` there names the version, the source and the hashes). Built as the static library `ants_sqlite` and linked by the dedicated server (not by the game or the web build).
- What: SQLite 3.53.4, <https://www.sqlite.org/>, by D. Richard Hipp and the SQLite developers.
- Licence: public domain. The author disclaims copyright to the source code (the blessing at the top of `sqlite3.h`); <https://www.sqlite.org/copyright.html>.

### Libre Franklin (font)

- Where: `assets/fonts/LibreFranklin-Medium.ttf` and `assets/fonts/LibreFranklin-Black.ttf` (with `assets/fonts/LibreFranklin-OFL.txt`), plus the web copy in `web/front/` (`LibreFranklin-Medium.ttf`, `LibreFranklin-OFL.txt`).
- What: Libre Franklin, Copyright 2020 The Libre Franklin Project Authors, <https://github.com/googlefonts/Libre-Franklin>.
- License: SIL Open Font License, Version 1.1. The full text is in `assets/fonts/LibreFranklin-OFL.txt`; it covers every weight of the family and stays together with the fonts.

### Libre Baskerville (dialog font)

- Where: `assets/fonts/LibreBaskerville-Regular.ttf` (with `assets/fonts/LibreBaskerville-OFL.txt`). The game draws dialog sentences and menu headings in it at run time; the web build preloads it with the rest of `assets/fonts/`.
- What: Libre Baskerville, Copyright 2012 The Libre Baskerville Project Authors, <https://github.com/impallari/Libre-Baskerville>.
- License: SIL Open Font License, Version 1.1. The full text is in `assets/fonts/LibreBaskerville-OFL.txt`; it stays together with the font, and the font is shipped unmodified under its own name, with the license text.

## Local files of the original, not part of the repository

- cnc-ddraw (the Windows DirectDraw wrapper <https://github.com/FunkyFr3sh/cnc-ddraw>: `Original-Ants/ddraw.dll`, `Original-Ants/ddraw.ini`,
  `Original-Ants/cnc-ddraw config.exe`) and the libretro GLSL shaders (<https://github.com/libretro/glsl-shaders>: `Original-Ants/Shaders/`) only run
  the original `Ants.exe` on Windows; the remake does not use them. They are not part of the repository and must not be added to it: a local setup
  of the original keeps them in `Original-Ants/`, and `.gitignore` keeps them out of every commit.

## Not in the repository (linked or downloaded by the build)

### SDL2 and SDL2_ttf

- Used by: the game program (`src/ants_app`) and its tests; not by the simulation, network, bot or replay libraries.
- Where they come from: the system or Homebrew packages on macOS and Linux; the official Windows development archives
  (`SDL2-devel-2.30.12-VC.zip` and `SDL2_ttf-devel-2.22.0-VC.zip` from <https://github.com/libsdl-org>) that `CMakeLists.txt` downloads on Windows;
  the Emscripten ports (`-sUSE_SDL=2 -sUSE_SDL_TTF=2`) of the web build.
- Licence: SDL2 and SDL2_ttf are published under the zlib licence (<https://www.libsdl.org/license.php>). SDL2_ttf in turn uses FreeType (the FreeType License, a BSD-style
  license with an acknowledgement clause, or the GNU GPL version 2: this project uses the FreeType License) and HarfBuzz (the "Old MIT" license), which come with their own
  licenses; the license files inside the archives or packages you use apply to the binaries you ship.
- The downloads of a release (`docs/DOWNLOAD_AND_CLIENT.md`) carry the libraries below, and the license text of each is in the folder `licenses/` of the download
  (`Resources/licenses/` of the macOS app); the check that a release makes fails for a library without one.
  - Windows zip: SDL2 2.30.12 and SDL2_ttf 2.22.0, the official Visual C++ builds (`SDL2-devel-2.30.12-VC.zip`, `SDL2_ttf-devel-2.22.0-VC.zip`) that `CMakeLists.txt` downloads and
    checks by hash. SDL2_ttf.dll has FreeType and HarfBuzz built in. The texts of SDL2 and SDL2_ttf are the files of those two archives; the texts of FreeType (the FreeType License
    and the GNU GPL version 2 it is offered under) and of HarfBuzz are the files of the SDL2_ttf 2.24.0 sources (the same licenses, from a release a little newer than the DLL's).
  - macOS app: SDL2 2.32.10 and SDL2_ttf 2.24.0, built from their release sources by the release workflow (checked by hash), for Apple silicon and Intel; SDL2_ttf has its own copies
    of FreeType and HarfBuzz built in. The texts are the files of those sources.
  - Linux download: the program's own libraries that a desktop may not have, taken from the Ubuntu 22.04 packages that the release is built with (SDL2, SDL2_ttf and what they need:
    FreeType, HarfBuzz and, as `ldd` lists them, the others they link); the text of each is the copyright file of the Debian package that owns the library.

### Electron, Chromium, Node.js, and electron-updater (desktop hub client)

- Used by: the **Ants & Uncles** desktop launcher and lobby hub (`electron-client/`).
- What: Electron (<https://www.electronjs.org/>), which bundles Chromium (<https://www.chromium.org/>) and Node.js (<https://nodejs.org/>), plus `electron-updater` (<https://github.com/electron-userland/electron-builder>) for desktop auto-updates (and dev-only `ws`, <https://github.com/websockets/ws>, MIT, used by the local dev stack and tests).
- License: Electron is licensed under the MIT License; Chromium is licensed under a BSD-3-Clause license and other open-source licenses; Node.js is licensed under the MIT License; `electron-updater` is licensed under the MIT License. Full license texts are shipped with Electron builds (`LICENSE`, `LICENSES.chromium.html`).

### DB-IP Lite, IP to Country Lite (the country list of the visit counter)

- Used by: the chat hub's image (`Dockerfile.hub`, `hub/geodata.py`), which fetches the monthly list from <https://download.db-ip.com/free/> when it is built and turns it into a small file; never at run time, never by the game or the web page. Without the file every country is unknown.
- Licence: Creative Commons Attribution 4.0 International (CC BY 4.0, <https://creativecommons.org/licenses/by/4.0/>). The credit that it asks for, "IP Geolocation by DB-IP" with a link to <https://db-ip.com>, is on the site's Legal page. The data is not in the repository, and no address is kept by the counter (`docs/ANALYTICS.md`).

### Pillow (image conversion and 3D preview rendering)

- Used by: the chat image converter (`Dockerfile.img`, pinned in `imgconv/requirements.txt`), the 3D asset pack stage (`Dockerfile`), and the server's 3D map thumbnail renderer (`Dockerfile.server`, `python3-pil`).
- What: Pillow, <https://python-pillow.org/> (fork of PIL).
- License: MIT-CMU (Historical Permission Notice and Disclaimer / HPND).

### NumPy (3D asset pack build and map preview rendering)

- Used by: the 3D asset pack stage (`Dockerfile`) and the server's 3D map thumbnail renderer (`Dockerfile.server`, `python3-numpy`).
- What: NumPy, <https://numpy.org/>.
- License: BSD-3-Clause License.

## Community Maps

### Community-Maps (`Community-Maps/`)

- Where: `Community-Maps/*.lvl`, `Community-Maps/maps.json`, and `Community-Maps/previews.json` (legacy 2D `Community-Maps/previews/` captures have been removed; 3D previews are rendered from `.lvl` files).
- What: player-created maps curated for *Ants* and *Ants 3D*.
- Attribution: each community map belongs to the player who created it (makers were not recorded systematically in `Community-Maps/maps.json`, though some map descriptions name their author; see `Community-Maps/README.md`). If you created a map here and want attribution updated or the map removed, open an issue at the project repository.
