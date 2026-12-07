# Third-party notices

This file lists the third-party code and fonts that are inside this repository or that the build downloads or links, and where the licence
text of each one can be found. This project's own source code and documents are under the MIT License (`LICENSE`). The original 1998 game's
artwork, sounds, music and maps are not covered by it: they belong to their copyright holders (see the next section).

## The original game's data (not this project's, to be replaced over time)

- Where: in the folder `Original-Ants/` exactly these files of the original game: the data archive `ants.chd` (the artwork, animations and sound
  effects), the map files `Maps/*.LVL` and the music files `*.mp3` and `*.MID`; plus their standalone runtime copies in `assets/maps/*.LVL`,
  `assets/audio/music/*.mp3`, and `assets/audio/sfx/*.wav` (decoded from `ants.chd`), and the data bundle that the web build packs from `assets/`.
  The font files `LibreFranklin-Medium.ttf`, `LibreFranklin-Black.ttf` and `LibreFranklin-OFL.txt` in `Original-Ants/` and `assets/fonts/` are not
  from the original game (see Libre Franklin below).
- What: the data of the 1998 game *Ants*. This project is a reverse-engineered remake; it does not own the original and cannot license it.
- Not here: the original game's program (`Ants.exe`) and its decompilation are not part of the repository. They are local references for the
  reverse engineering: an owner of the original game keeps a copy at `Original-Ants/Ants.exe` (and `docs/legacy/Ants.exe.c`), which `.gitignore`
  keeps out of every commit; the tests do not need them (see `docs/ORIGINAL_PROGRAM.md`).
- Why the data is here: so that the remake can run and so that its tests can compare it with the original. Replacing the original artwork with open
  material is planned as a separate, later project.
- Pictures made from it: the sprites in `asset_catalog/sprites/` and the pictures in `web/front/` (cut out of that artwork and of screenshots of the game) are the original's artwork too,
  not this project's.
  The map maker's sprite atlas (`mapmaker_atlas/`: two sheets and an index that `tools/map_atlas.py` makes from those sprites and their animation table when the web image is built; no
  copy is committed) is the original's artwork too.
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

### Libre Franklin (font)

- Where: `assets/fonts/LibreFranklin-Medium.ttf` and `assets/fonts/LibreFranklin-Black.ttf` (with `assets/fonts/LibreFranklin-OFL.txt`), plus the legacy copy in `Original-Ants/` and the web copy in `web/front/` (`LibreFranklin-Medium.ttf`, `LibreFranklin-OFL.txt`).
- What: Libre Franklin, Copyright 2020 The Libre Franklin Project Authors, <https://github.com/googlefonts/Libre-Franklin>.
- License: SIL Open Font License, Version 1.1. The full text is in `assets/fonts/LibreFranklin-OFL.txt` (and `Original-Ants/LibreFranklin-OFL.txt`); it covers every weight of the family and stays together with the fonts.

### Libre Baskerville and Lora (fonts of the HUD art)

- Where: Libre Baskerville is in `assets/fonts/LibreBaskerville-Regular.ttf` (with `assets/fonts/LibreBaskerville-OFL.txt`) and `assets/hud_art/LibreBaskerville-Regular.ttf` (with `assets/hud_art/LibreBaskerville-OFL.txt`). The generator of the HUD art (`tools/hud_art/`) sets the lettering of the pictures in it, and the game draws the sentences of the dialogs in it at run time (the quit and alliance questions, "Get ready to play!", the countdown card's lines); the web build preloads it with the rest of `assets/fonts`. Lora is `tools/hud_art/fonts/Lora-BoldItalic.ttf` with `Lora-OFL.txt` beside it: only the generator reads it, the letters are baked into the sprites and the game ships no file of Lora.
- What: Libre Baskerville, Copyright 2012 The Libre Baskerville Project Authors, <https://github.com/impallari/Libre-Baskerville>; Lora, Copyright 2011 The Lora Project Authors, <https://github.com/cyrealtype/Lora-Cyrillic>.
- Licence: SIL Open Font License, Version 1.1. The full text is in each licence file; it stays together with the fonts, and the font is shipped unmodified under its own name, with the licence text.
- The pictures of `assets/hud_art/` are this project's own drawings (MIT, like its code), made by that generator; they are not the original game's artwork.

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

## Community Maps

### Community-Maps (`Community-Maps/`)

- Where: `Community-Maps/*.lvl`, `Community-Maps/maps.json`, and generated preview thumbnails in `Community-Maps/previews/`.
- What: player-created maps curated for *Ants* and *Ants 3D*.
- Attribution: each community map belongs to the player who created it (makers were not recorded systematically in `Community-Maps/maps.json`, though some map descriptions name their author; see `Community-Maps/README.md`). If you created a map here and want attribution updated or the map removed, open an issue at the project repository.
