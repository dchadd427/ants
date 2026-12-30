# =============================================================================
# Stage 1: Emscripten's libraries and ports, made once per Emscripten version
# =============================================================================
# Emscripten makes its system libraries (libc, libc++, ...) and fetches and builds its ports (SDL3, SDL3_ttf, FreeType, HarfBuzz) the first time that a program needs them: about 100 seconds of
# a build that starts from a clean emsdk. This stage does it with a small program (docker/emsdk_warm.cpp) before any file of the game is copied, in the two flavours that CMake builds (the game's
# flags of src/ants_app/CMakeLists.txt, the map core's of CMakeLists.txt), so that its layers are reused by every build until the version below or the program changes. The build log of the
# stage after it must show no "generating system library" and no "retrieving port" line. ccache (the compile of the stage after it uses it through EM_COMPILER_WRAPPER) is installed here too.
# The base image is pinned by tag and digest: the digest is what is pulled, the tag is for the reader and for Dependabot (.github/dependabot.yml), which raises the pair to a newer one in a pull request that CI builds.
# Emscripten's image is one image for each processor, the same release of both (5.0.7): the x86-64 one has the tag as it is, the arm64 one has `-arm64` after it, each pinned by its own digest. The stage `emsdk-warm`
# starts from the one for the processor that builds (BuildKit sets TARGETARCH): an x86-64 machine (the host of the site, GitHub's machines) takes the first, an arm64 machine (an Apple-silicon Mac, say) takes the second
# and compiles without emulation. A build for the other processor (`docker build --platform linux/amd64`) takes the other image and is emulated, which is several times slower. The two lines are raised together by
# Dependabot, and a test keeps them one release.
ARG TARGETARCH
FROM emscripten/emsdk:5.0.7@sha256:c2ac84c26ee40ae2f2c5a15bd3f9e608d1959e1b37413fa7f08138046a188dc5 AS emsdk-amd64
FROM emscripten/emsdk:5.0.7-arm64@sha256:19b3a361d84262c1cd133a29fb84368678bab32aee47e074fcd83a216566330c AS emsdk-arm64
FROM emsdk-${TARGETARCH} AS emsdk-warm

RUN apt-get update && \
    apt-get install -y --no-install-recommends ccache && \
    rm -rf /var/lib/apt/lists/*

COPY docker/emsdk_warm.cpp /warm/emsdk_warm.cpp
RUN cd /warm && \
    em++ -O3 -DNDEBUG -std=c++17 -msimd128 emsdk_warm.cpp --use-port=sdl3 --use-port=sdl3_ttf -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=268435456 -sMAXIMUM_MEMORY=536870912 -sWASM=1 -sFORCE_FILESYSTEM=1 "-sEXPORTED_RUNTIME_METHODS=['FS','UTF8ToString']" -o warm_game.html && \
    em++ -Oz -flto -fwasm-exceptions -std=c++17 -DWARM_CORE emsdk_warm.cpp --no-entry -sMODULARIZE=1 -sEXPORT_NAME=createWarm -sENVIRONMENT=web,worker,node -sFILESYSTEM=0 -sALLOW_MEMORY_GROWTH=1 -sMALLOC=emmalloc -sEXPORTED_FUNCTIONS=_warm_core -o warm_core.js && \
    test -s warm_game.wasm && test -s warm_core.wasm && \
    rm -rf /warm

# =============================================================================
# Stage 2: Stylized 3D Game Packs (ANTS3DPK) & Procedural 3D Map Previews
# =============================================================================
# Kept in its own small stage before builder so Emscripten's warm stage stays untouched and builder can COPY --from=ant-models.
# Pinned by tag and digest (same Debian base as Dockerfile.server; Dependabot updates it weekly).
FROM debian:13-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979 AS ant-models-env

RUN apt-get update && \
    apt-get install -y --no-install-recommends python3 python3-numpy python3-pil && \
    rm -rf /var/lib/apt/lists/*

FROM ant-models-env AS ant-models

WORKDIR /src

# 3D model/preview build inputs: pixel-free anim_meta.bin, procedural 3D PBR atlas/ground masks, official & community .LVL layouts (assets/maps/ holds the six 1998 maps; ZERO ants.chd or asset_catalog/).
COPY assets/metadata/ /src/assets/metadata/
COPY assets/ui_3d/mapmaker_atlas_3d/ /src/assets/ui_3d/mapmaker_atlas_3d/
COPY assets/maps/ /src/assets/maps/
COPY Community-Maps/*.lvl Community-Maps/*.LVL /src/Community-Maps/
COPY tools/export_anim_meta.py tools/library_guard.py tools/render_map_preview_3d.py /src/tools/
COPY tools/ant_models/ /src/tools/ant_models/

# Build deterministic full-detail ANTS3DPK v1 game packs for the WebAssembly index.data bundle (same mesh detail as Desktop Native; kept outside assets/ so tools/web_without_docker.py's shared /src survives builder's stub cleanup, and stripped of *.gz since builder gzips index.data as a whole).
RUN python3 -m tools.ant_models.build_game_pack --out models_3d_pack --quiet && \
    rm -f models_3d_pack/*.gz && \
    for f in manifest_3d.json textures_3d.pack ants_3d.pack items_3d.pack terrain_3d.pack; do \
        test -s "models_3d_pack/${f}" || exit 1; \
    done

# Render 100% original 640x640 HD 3D community & official map previews (WebP + PNG) from .LVL layouts using our procedural 3D map atlas (ZERO legacy 2D previews).
RUN python3 tools/render_map_preview_3d.py --batch-dir Community-Maps --batch-out community_previews_3d --size 640 --formats webp,png --atlas-dir assets/ui_3d/mapmaker_atlas_3d && \
    python3 tools/render_map_preview_3d.py --batch-dir assets/maps --batch-out community_previews_3d --size 640 --formats webp,png --atlas-dir assets/ui_3d/mapmaker_atlas_3d && \
    [ "$(find community_previews_3d -name '*.webp' | wc -l)" -ge 500 ] && \
    [ "$(find community_previews_3d -name '*.png' | wc -l)" -ge 500 ]

# =============================================================================
# Stage 3: Build WebAssembly Target via Emscripten SDK
# =============================================================================
# The layers of this stage are ordered by how often their input changes, so that a release that changes no C++ does not compile the game again:
#   1. the build files and the sources: the compile reads nothing else (CMakeLists.txt, cmake/, include/, src/, third_party/cgltf/; the web build has no mbedtls, sqlite or tools/ in it);
#   2. the file VERSION, web/shell.html, assets/maps/, assets/audio/, assets/fonts/, assets/metadata/, assets/ui_3d/, and assets/models_3d/ (from ant-models): only the link reads them (the page's template and the data package). They are stubs in layer 1, which compiles and links with them, and the
#      real ones replace them here: the version is a constant in a header that CMake generates from VERSION, so the few files that include it (the four files src/ants_app/application*.cpp, and the generated build id file) are compiled again,
#      then the game is linked again (the map core is not: nothing of it reads these);
#   3. everything else (the pages, the stamps, the changelog), below.
# ccache (a BuildKit cache mount, kept by the host between builds and never part of the image; `RUN --mount` needs BuildKit: docs/BUILD_AND_RUN.md) makes a compile of unchanged sources a copy.
FROM emsdk-warm AS builder

WORKDIR /src
ENV CCACHE_DIR=/root/.ccache CCACHE_MAXSIZE=1G

COPY CMakeLists.txt ./
COPY cmake/ ./cmake/
COPY include/ ./include/
COPY src/ ./src/
COPY third_party/cgltf/ ./third_party/cgltf/

# The stubs of what only the link reads (CMake checks the format of VERSION, and the stub is a number that no release has, so that the guard below can tell it from the real one; emcc wants {{{ SCRIPT }}} in the template)
RUN echo 999.999.999 > VERSION && \
    mkdir -p web assets/maps assets/tutorial assets/audio assets/fonts assets/metadata assets/ui_3d/cursors assets/models_3d && \
    echo '{{{ SCRIPT }}}' > web/shell.html && \
    echo stub > assets/maps/stub.txt && \
    echo stub > assets/tutorial/TUTORIAL.LVL && \
    echo stub > assets/audio/stub.txt && \
    echo stub > assets/fonts/stub.txt && \
    echo stub > assets/metadata/anim_meta.bin && \
    echo stub > assets/ui_3d/cursors/stub.txt && \
    for f in ants_logo.png app_icon_3d.png btn_icons.png btn_primary_idle.png btn_primary_hover.png btn_secondary_idle.png btn_secondary_hover.png btn_rejoin_idle.png; do echo stub > "assets/ui_3d/${f}"; done && \
    for f in manifest_3d.json textures_3d.pack ants_3d.pack items_3d.pack terrain_3d.pack; do echo stub > "assets/models_3d/${f}"; done

# Configure and compile using default Makefiles
RUN --mount=type=cache,target=/root/.ccache,id=ants-ccache-web \
    if command -v ccache > /dev/null 2>&1; then export EM_COMPILER_WRAPPER="$(command -v ccache)"; ccache -z > /dev/null; fi && \
    emcmake cmake -B build_web \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTS=OFF && \
    cmake --build build_web -j$(nproc) && \
    (ccache -s || true)

# The real version, template of the game page and data package: the link's outputs are removed so that CMake links again (it does not know that these are inputs of the link). The checks after the link look at
# the product and not only at the header: the program holds the real version text and not the stub's, the data package is the real one (about 55 MB; the stub's is a few bytes) and the page is the real template (it still has the placeholders
# that the stamps below fill in).
RUN rm -rf VERSION web assets
COPY VERSION ./VERSION
COPY web/shell.html ./web/shell.html
COPY assets/maps/ ./assets/maps/
COPY assets/tutorial/ ./assets/tutorial/
COPY assets/audio/ ./assets/audio/
COPY assets/fonts/ ./assets/fonts/
COPY assets/metadata/ ./assets/metadata/
COPY assets/ui_3d/ ./assets/ui_3d/
COPY --from=ant-models /src/models_3d_pack/ ./assets/models_3d/
RUN --mount=type=cache,target=/root/.ccache,id=ants-ccache-web \
    if command -v ccache > /dev/null 2>&1; then export EM_COMPILER_WRAPPER="$(command -v ccache)"; ccache -z > /dev/null; fi && \
    rm -f build_web/src/ants_app/index.html build_web/src/ants_app/index.js build_web/src/ants_app/index.wasm build_web/src/ants_app/index.data && \
    emcmake cmake -B build_web \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTS=OFF && \
    grep -q "\"v$(head -n 1 VERSION | tr -d '[:space:]')\"" build_web/generated/ants_app/version.hpp && \
    cmake --build build_web -j$(nproc) && \
    test -s build_web/src/ants_app/index.html && test -s build_web/src/ants_app/index.wasm && \
    [ "$(stat -c %s build_web/src/ants_app/index.data)" -gt 1000000 ] && \
    grep -a -q -F "v$(head -n 1 VERSION | tr -d '[:space:]')" build_web/src/ants_app/index.wasm && \
    ! grep -a -q -F "v999.999.999" build_web/src/ants_app/index.wasm && \
    grep -q '@@DATA_SIZE@@' build_web/src/ants_app/index.html && grep -q '@@GAME_VERSION@@' build_web/src/ants_app/index.html && \
    (ccache -s || true)

# The three big files of the game are compressed once, here, and nginx sends the compressed copy to a browser that accepts gzip (gzip_static in docker/nginx.conf; the plain files stay, for a browser that does not): compressing
# index.data (19 MB) and index.wasm (4 MB) again for every request cost nginx half a second and a fifth of a second of one core each time. -9 makes them smaller than nginx's own level 6, -n leaves the name and the time out of the
# file. The COPY of index.* below takes the .gz files with the rest. The build stops if one is missing or empty.
RUN cd build_web/src/ants_app && for f in index.data index.wasm index.js; do gzip -9 -n -k "$f" && test -s "$f.gz" || exit 1; done

# The pages of web/ (the match history, the legal page, the map maker), and the stamps of the build that the compile does not read: the build timestamp (JS, WASM and data bundles share lockstep versioning) and the game's version text
# (the file VERSION) go into the game page that the link made from shell.html (its footer) and into the pages that have the bar at the top (matches.html, match.html,
# legal.html and mapmaker.html: the data attributes of the bar, which the Menu shows as its last line), and the map maker's own version (web/MAPMAKER_VERSION) is checked against web/mapmaker.html
COPY web/ ./web/
RUN BUILD_TIME=$(date +%s) && \
    GAME_VERSION="v$(head -n 1 VERSION | tr -d '[:space:]')" && \
    MAPMAKER_VERSION="v$(head -n 1 web/MAPMAKER_VERSION | tr -d '[:space:]')" && \
    case "${GAME_VERSION}" in v[0-9]*.[0-9]*.[0-9]*) ;; *) echo "VERSION is not MAJOR.MINOR.PATCH: ${GAME_VERSION}" >&2; exit 1 ;; esac && \
    case "${MAPMAKER_VERSION}" in v[0-9]*.[0-9]*.[0-9]*) ;; *) echo "MAPMAKER_VERSION is not MAJOR.MINOR.PATCH: ${MAPMAKER_VERSION}" >&2; exit 1 ;; esac && \
    grep -q "data-maker=\"${MAPMAKER_VERSION}\"" web/mapmaker.html && \
    sed -i "s/@@BUILD_TIMESTAMP@@/${BUILD_TIME}/g; s/@@GAME_VERSION@@/${GAME_VERSION}/g" build_web/src/ants_app/index.html web/matches.html web/match.html web/legal.html web/mapmaker.html && \
    ! grep -q '@@GAME_VERSION@@' build_web/src/ants_app/index.html web/matches.html web/match.html web/legal.html web/mapmaker.html

# Append dynamic build cache-buster to the index.js script tag (only a <script> tag: the page adds the ?v= to its own script address itself, and a sed over every `src=index.js`
# gave that one a second ?v=) to prevent stale browser caching, and write the exact size of index.data into the page (the page refuses a download of another size: a captive portal's
# web page that answers "200 OK"). The build stops if either did not work.
RUN BUILD_TIME=$(date +%s) && \
    PAGE=/src/build_web/src/ants_app/index.html && \
    sed -i -E 's/(<script[^>]* src=)("?)index\.js("?)/\1\2index.js?v='"${BUILD_TIME}"'\3/g' "$PAGE" && \
    DATA_SIZE=$(stat -c %s /src/build_web/src/ants_app/index.data) && \
    sed -i "s/@@DATA_SIZE@@/${DATA_SIZE}/g" "$PAGE" && \
    grep -q "index.js?v=${BUILD_TIME}" "$PAGE" && \
    ! grep -q '@@DATA_SIZE@@' "$PAGE" && \
    ! grep -Eq 'index\.js\?v=[0-9]+\?v=' "$PAGE"

# Which build this is (the footers of the front page and of the game page, and the Menu of every other page, name it), found AFTER the compile layers so that a new commit does not recompile the game
# (the page is the only place of the web build that shows it; the compiled game's own ants::BUILD_ID is "unknown" here and nothing in the browser prints it). The first of:
# the build argument ANTS_BUILD_ID (docker build --build-arg ANTS_BUILD_ID=$(git rev-parse --short HEAD) .; a compose file's build.args), the commit named by the HEAD and refs files
# of the repository's .git folder (a stack that a deployment tool builds from a clone has them: .dockerignore lets only these three through, never .git/config), the UTC build time.
# (`COPY VERSION .git* ...` copies VERSION, the two files .gitattributes / .gitignore and, when the context has a .git folder, the three entries that .dockerignore lets through; it works with and without a .git folder.)
# docker/resolve_build_id.sh says which one it used in the build log.
ARG ANTS_BUILD_ID=
COPY docker/resolve_build_id.sh /src/docker/resolve_build_id.sh
COPY VERSION .git* /src/gitinfo/
RUN BUILD_ID="$(sh /src/docker/resolve_build_id.sh "${ANTS_BUILD_ID}" /src/gitinfo)" && \
    BUILD_DATE="$(TZ=PST8PDT,M3.2.0,M11.1.0 date '+%Y-%m-%d %H:%M PT')" && \
    echo "${BUILD_ID}" > /src/build_id.txt && \
    echo "${BUILD_DATE}" > /src/build_date.txt && \
    PAGE=/src/build_web/src/ants_app/index.html && \
    sed -i "s/@@BUILD_ID@@/${BUILD_ID}/g; s/@@BUILD_DATE@@/${BUILD_DATE}/g" "$PAGE" /src/web/matches.html /src/web/match.html /src/web/legal.html /src/web/mapmaker.html && \
    ! grep -q '@@BUILD_' "$PAGE" /src/web/matches.html /src/web/match.html /src/web/legal.html /src/web/mapmaker.html && \
    grep -Eq "id=\"?game-build-id\"?>${BUILD_ID}<" "$PAGE" && \
    grep -Eq "id=\"?game-build-date\"?>\\(${BUILD_DATE}\\)<" "$PAGE" && \
    for BARRED in matches match legal mapmaker; do \
        grep -Eq "data-build=\"${BUILD_ID}\"" /src/web/${BARRED}.html && grep -Eq "data-built=\"${BUILD_DATE}\"" /src/web/${BARRED}.html || exit 1; \
    done

# The admin page has the bar too (docs/SITE_NAV.md): the same three stamps as the other pages with a bar, from the same places (the file VERSION and the two files that the layer above wrote), so that the Menu and
# the page's Status show which build this is. The build stops if a placeholder is left.
RUN GAME_VERSION="v$(head -n 1 VERSION | tr -d '[:space:]')" && \
    BUILD_ID="$(cat /src/build_id.txt)" && \
    BUILD_DATE="$(cat /src/build_date.txt)" && \
    sed -i "s/@@GAME_VERSION@@/${GAME_VERSION}/g; s/@@BUILD_ID@@/${BUILD_ID}/g; s/@@BUILD_DATE@@/${BUILD_DATE}/g" /src/web/admin.html && \
    ! grep -q '@@' /src/web/admin.html && \
    grep -Eq "data-version=\"${GAME_VERSION}\" data-build=\"${BUILD_ID}\" data-built=\"${BUILD_DATE}\"" /src/web/admin.html

# The pages carry two placeholders for a site label, which the production site does not use: they become nothing (the same layer as the build id: the compile layers above do not depend on it).
RUN cp /src/web/matches.html /src/matches.html && cp /src/web/match.html /src/match.html && cp /src/web/legal.html /src/legal.html && if [ -f /src/web/mapmaker.html ]; then cp /src/web/mapmaker.html /src/mapmaker.html; fi && \
    for PAGE in /src/build_web/src/ants_app/index.html /src/matches.html /src/match.html; do \
        sed -i "s|@@SITE_TITLE@@||g; s|@@SITE_FOOTER@@||g" "$PAGE" || exit 1; \
        if grep -q -e '@@SITE_TITLE@@' -e '@@SITE_FOOTER@@' "$PAGE"; then echo "a site placeholder is left in $PAGE" >&2; exit 1; fi; \
    done

# Build the changelog page (CHANGELOG.md -> changelog.html; no dependencies) after the compile layers so that editing the changelog does not rebuild the game, and with it the data file of the update notice
# (whats_new.json: the live version and the lines that the changelog wrote for players, docs/SITE_NAV.md "The update notice"; the build stops when a line of those names the operator's side)
COPY CHANGELOG.md /src/changelog/CHANGELOG.md
COPY tools/changelog_to_html.py tools/public_changelog.py /src/changelog/
RUN cd /src/changelog && \
    GAME_VERSION="v$(head -n 1 /src/VERSION | tr -d '[:space:]')" && \
    BUILD_ID="$(cat /src/build_id.txt)" && \
    BUILD_DATE="$(cat /src/build_date.txt)" && \
    python3 changelog_to_html.py CHANGELOG.md changelog.html --version "${GAME_VERSION}" --build-id "${BUILD_ID}" --build-date "${BUILD_DATE}" --whats-new whats_new.json && \
    test -s changelog.html && test -s whats_new.json

# The pages of the map library (docs/MAP_PAGES.md): one page for each map at /map/NAME and the index at /map-library, made by tools/map_pages.py (Python standard library only) from the six maps of /src/assets/maps (the folder that the link above packed) and the players' maps of
# Community-Maps (read only; the pictures are the ones the runner stage below copies), from the template web/map_pages/page.html, with the same stamps as the other pages (the files of the layers above) and the site's address (web/SITE_ORIGIN, which
# the tool checks). It also writes the other names of the maps that were shared under several (nginx/moved.map: a 301 each) and the addresses for the sitemap (addresses.txt, read by the layer after this one). After the compile layers, so that it
# does not rebuild the game. The build stops if the tool fails, a page is missing or a slot of the template is left.
COPY tools/seo_files.py tools/map_pages.py tools/map_page_slugs.json tools/library_guard.py /src/tools/
COPY Community-Maps/maps.json Community-Maps/*.lvl Community-Maps/*.LVL /src/Community-Maps/
RUN ORIGIN="$(head -n 1 /src/web/SITE_ORIGIN | tr -d '[:space:]')" && \
    python3 tools/map_pages.py "${ORIGIN}" /src/map_site --version "v$(head -n 1 /src/VERSION | tr -d '[:space:]')" --build-id "$(cat /src/build_id.txt)" --build-date "$(cat /src/build_date.txt)" && \
    test -s /src/map_site/html/map_pages/map/treasure.html && test -s /src/map_site/html/map_pages/library/1.html && test -s /src/map_site/html/map_library_data.js && test -s /src/map_site/addresses.txt && \
    ! grep -rlE '@@(TITLE|DESCRIPTION|CANONICAL|IMAGE|BODY|SCRIPTS|GAME_VERSION|BUILD_ID|BUILD_DATE)@@' /src/map_site/html

# The front page (electron-client/renderer/index.html) is stamped with the site's address in the same layer as the pages of web/ (its share card names the address),
# and gets the web update-reload banner (update_notice.css/js + data-version/data-build/data-built on header.topnav) so browser visitors see build info and new deploys immediately without affecting Electron: the runner takes the finished file from here.
ARG ANTS_BUILD_NUMBER=
COPY electron-client/renderer/index.html /src/lobby.html
RUN GAME_VERSION="v$(head -n 1 /src/VERSION | tr -d '[:space:]')" && \
    BUILD_ID="$(cat /src/build_id.txt)" && \
    BUILD_DATE="$(cat /src/build_date.txt)" && \
    BUILD_NUMBER="$(printf '%s' "${ANTS_BUILD_NUMBER}" | tr -cd '0-9')" && \
    HEADER_STAMP="data-version=\"${GAME_VERSION}\" data-build=\"${BUILD_ID}\" data-built=\"${BUILD_DATE}\"" && \
    if [ -n "${BUILD_NUMBER}" ]; then HEADER_STAMP="${HEADER_STAMP} data-build-number=\"${BUILD_NUMBER}\""; fi && \
    sed -i "s|<header class=\"topnav\">|<header class=\"topnav\" ${HEADER_STAMP}>|" /src/lobby.html && \
    sed -i 's|</head>|  <link rel="stylesheet" href="/update_notice.css" />\n</head>|' /src/lobby.html && \
    sed -i 's|</body>|  <script src="/update_notice.js"></script>\n</body>|' /src/lobby.html && \
    grep -q "header class=\"topnav\" data-version=\"${GAME_VERSION}\"" /src/lobby.html && \
    grep -q "data-build=\"${BUILD_ID}\"" /src/lobby.html && \
    grep -q "data-built=\"${BUILD_DATE}\"" /src/lobby.html && \
    grep -q 'href="/update_notice.css"' /src/lobby.html && \
    grep -q 'src="/update_notice.js"' /src/lobby.html

# The address that the pages name themselves by (web/SITE_ORIGIN, one line): the canonical link, the share card's address and picture and the structured data of a page carry @@SITE_ORIGIN@@, which becomes that address here, in the finished pages
# (after the stamps and the changelog above, so that none of them depends on it; docs/BUILD_AND_RUN_DOCKER.md "Search engines and share cards"), and tools/seo_files.py makes robots.txt and sitemap.xml with the same address, and sitemap-library.xml for the map pages
# (the addresses that the layer above wrote). It refuses an address that is not an origin before anything uses it. The build stops if a placeholder is left or a file is empty.
RUN ORIGIN="$(head -n 1 /src/web/SITE_ORIGIN | tr -d '[:space:]')" && \
    python3 tools/seo_files.py "${ORIGIN}" /src --pages /src/map_site/addresses.txt && \
    for PAGE in /src/build_web/src/ants_app/index.html /src/matches.html /src/match.html /src/legal.html /src/mapmaker.html /src/lobby.html /src/changelog/changelog.html; do \
        sed -i "s|@@SITE_ORIGIN@@|${ORIGIN}|g" "$PAGE" || exit 1; \
        if grep -q '@@SITE_ORIGIN@@' "$PAGE"; then echo "the site's address is left as a placeholder in $PAGE" >&2; exit 1; fi; \
    done && \
    test -s /src/robots.txt && test -s /src/sitemap.xml && test -s /src/sitemap-library.xml

# Stamp local CSS/JS references across all built HTML pages with a deterministic content hash so browsers never serve stale stylesheets or scripts after a deploy.
COPY tools/stamp_web_assets.py /src/tools/stamp_web_assets.py
COPY electron-client/renderer/*.css electron-client/renderer/*.js /src/electron-client/renderer/
COPY electron-client/src/*.js /src/electron-client/src/
RUN python3 tools/stamp_web_assets.py \
        --auto-hash /src/web \
        --auto-hash /src/electron-client \
        /src/build_web/src/ants_app/index.html \
        /src/lobby.html \
        /src/matches.html \
        /src/match.html \
        /src/legal.html \
        /src/mapmaker.html \
        /src/web/admin.html \
        /src/changelog/changelog.html \
        --root /src/map_site/html

# Compute content-addressed hashes for the heavy WebAssembly game payload and stamp them into index.html (runner hardlinks /assets/<sha8>/ copies below).
COPY tools/hash_game_assets.py /src/tools/hash_game_assets.py
RUN python3 tools/hash_game_assets.py \
        --dir /src/build_web/src/ants_app \
        --html /src/build_web/src/ants_app/index.html \
        --no-emit && \
    ! grep -Eq '@@(ASSET_ORIGIN|DATA_HASH|WASM_HASH|JS_HASH)@@' /src/build_web/src/ants_app/index.html


# The skills that teach a person's own AI to make maps (docs/MAP_AI.md, "The skills"): the committed folders of ai_skills/ packed by tools/make_ai_skills.py --build (Python standard library only; it reads nothing but
# ai_skills/, the tests hold the numbers inside the skills to their sources) into one zip for each skill, all.zip, the folders and index.json, served at /ai/skills/. After the compile layers, so that it does not rebuild the game.
COPY ai_skills/ /src/ai_skills/
COPY tools/make_ai_skills.py /src/tools/make_ai_skills.py
RUN python3 tools/make_ai_skills.py --build ai_site && test -s ai_site/ai/skills/index.json && test -s ai_site/ai/skills/all.zip && test -s ai_site/ai/skills/ants-map-guide/SKILL.md

# =============================================================================
# Stage 4: Assemble Allowlisted Static Web Root, Map Files, and Nginx Config
# =============================================================================
# Starts from builder (which already holds web/, electron-client/, assets/, Community-Maps/, lvl_core, stamped pages, changelog, SEO, map_site, and ai_site) so staging all allowlisted files takes 1 tiny COPY + 1 fast RUN instead of ~90 BuildKit COPY snapshots.
FROM builder AS web-stage

# Custom Nginx configuration, trusted reverse-proxy list (docs/SERVER.md "Behind a reverse proxy"), and 14-day rotating log wrapper (docs/BUILD_AND_RUN.md "The web server's logs")
COPY docker/nginx.conf docker/trusted-proxies.conf docker/web-log.sh /src/docker_nginx/

# Assemble exact allowlisted /src/web_stage/{html,srv_maps_files,etc_nginx} trees in a single deterministic step (never copies web/site_hooks.js stub, whole web/site/ folder, or non-allowlisted web/ files; one entry per line for clean diffs)
RUN set -e && \
    rm -rf /src/web_stage && \
    mkdir -p \
        /src/web_stage/html/assets/ui_3d \
        /src/web_stage/html/src \
        /src/web_stage/html/front \
        /src/web_stage/html/mapmaker_atlas_3d \
        /src/web_stage/html/ai \
        /src/web_stage/srv_maps_files \
        /src/web_stage/etc_nginx/conf.d \
        /src/web_stage/etc_nginx/ants-trusted-proxies \
        /src/web_stage/etc_nginx/ants-map-pages && \
    cp -a /src/Community-Maps/*.lvl /src/Community-Maps/*.LVL /src/web_stage/srv_maps_files/ && \
    cp -a /src/assets/maps/*.LVL /src/web_stage/srv_maps_files/ && \
    cp -a /src/assets/ui_3d/app_icon_3d.png /src/assets/ui_3d/ants_logo.png /src/web_stage/html/assets/ui_3d/ && \
    cp -a /src/assets/ui_3d/emojis /src/assets/ui_3d/lobby_art /src/assets/ui_3d/map_previews_3d /src/web_stage/html/assets/ui_3d/ && \
    cp -a /src/assets/ui_3d/mapmaker_atlas_3d/. /src/web_stage/html/mapmaker_atlas_3d/ && \
    cp -a /src/web/front/. /src/web_stage/html/front/ && \
    cp -a \
        /src/electron-client/src/themes.js \
        /src/electron-client/src/lobby_pool.js \
        /src/electron-client/src/lobby_teams.js \
        /src/electron-client/src/map_catalog.js \
        /src/electron-client/src/settings_ini.js \
        /src/electron-client/src/build_info.js \
        /src/electron-client/src/protocol_guard.js \
        /src/electron-client/src/web_tab_guard.js \
        /src/web_stage/html/src/ && \
    cp -a \
        /src/electron-client/renderer/styles.css \
        /src/electron-client/renderer/compact_rooms.css \
        /src/electron-client/renderer/themes.css \
        /src/electron-client/renderer/map_picker.css \
        /src/electron-client/renderer/match_detail.css \
        /src/electron-client/renderer/chat_plus.css \
        /src/electron-client/renderer/chat_images.css \
        /src/electron-client/renderer/chat_talk.css \
        /src/electron-client/renderer/app.js \
        /src/electron-client/renderer/desktop_handoff.js \
        /src/electron-client/renderer/client_updater.js \
        /src/electron-client/renderer/mobile_navigation.js \
        /src/electron-client/renderer/profile_images.js \
        /src/electron-client/renderer/wasm_prefetch.js \
        /src/electron-client/renderer/pwa.js \
        /src/electron-client/renderer/platform_bridge.js \
        /src/electron-client/renderer/auth_popup_done.js \
        /src/electron-client/renderer/name_sheet.js \
        /src/electron-client/renderer/match_detail.js \
        /src/electron-client/renderer/match_history.js \
        /src/electron-client/renderer/map_picker.js \
        /src/electron-client/renderer/lobby_audio.js \
        /src/electron-client/renderer/chat_plus.js \
        /src/electron-client/renderer/chat_images.js \
        /src/electron-client/renderer/chat_talk.js \
        /src/electron-client/renderer/ui_modals.js \
        /src/electron-client/renderer/hotkeys_ui.js \
        /src/electron-client/renderer/gamepad_ui.js \
        /src/web_stage/html/ && \
    cp -a \
        /src/web/lvl_core_api.js \
        /src/web/manifest.webmanifest \
        /src/web/sw.js \
        /src/web/icon-*.png \
        /src/web/favicon.* \
        /src/web/favicon-48.png \
        /src/web/favicon-96.png \
        /src/web/apple-touch-icon.png \
        /src/web/404.html \
        /src/web/50x.html \
        /src/web/map_pages.css \
        /src/web/map_library.js \
        /src/web/map_plays.js \
        /src/web/matches.css \
        /src/web/site_nav.css \
        /src/web/site_nav.js \
        /src/web/site_theme.css \
        /src/web/site_theme_sync.js \
        /src/web/site/site_hooks.js \
        /src/web/site/mapmaker_site.js \
        /src/web/site/site_topnav.js \
        /src/web/update_notice.css \
        /src/web/update_notice.js \
        /src/web/analytics.js \
        /src/web/player.css \
        /src/web/player_init.js \
        /src/web/player_boot.js \
        /src/web/player_viewport.js \
        /src/web/player_leave.js \
        /src/web/player_replay.js \
        /src/web/match_stats.css \
        /src/web/replay_page.js \
        /src/web/history_page.js \
        /src/web/match_stats.js \
        /src/web/death_map.css \
        /src/web/death_map.js \
        /src/web/replay_activity.css \
        /src/web/replay_activity.js \
        /src/web/replay_plays.js \
        /src/web/replay_likes.js \
        /src/web/replay_stats.css \
        /src/web/rejoin_key.js \
        /src/web/hub_here.js \
        /src/web/shapes.js \
        /src/web/shape_picker.js \
        /src/web/map_files.js \
        /src/web/countdown_button.js \
        /src/web/alert_core.js \
        /src/web/hud_fullscreen.js \
        /src/web/wake_lock.js \
        /src/web/local_time.js \
        /src/web/touch_keys.js \
        /src/web/touch_keys.css \
        /src/web/gamepad_bridge.js \
        /src/web/game_menu.js \
        /src/web/game_menu.css \
        /src/web/admin.css \
        /src/web/admin_map_pick.js \
        /src/web/admin_bots.js \
        /src/web/admin_rooms.js \
        /src/web/admin_analytics.js \
        /src/web/admin_analytics.css \
        /src/web/admin_discord.js \
        /src/web/admin_page.js \
        /src/web_stage/html/ && \
    cp -a \
        /src/build_web/lvl_core/lvl_core.js \
        /src/build_web/lvl_core/lvl_core.wasm \
        /src/lobby.html \
        /src/matches.html \
        /src/match.html \
        /src/mapmaker.html \
        /src/legal.html \
        /src/changelog/changelog.html \
        /src/changelog/whats_new.json \
        /src/robots.txt \
        /src/sitemap.xml \
        /src/sitemap-library.xml \
        /src/web/admin.html \
        /src/web_stage/html/ && \
    cp -a /src/map_site/html/. /src/web_stage/html/ && \
    cp -a /src/ai_site/ai/. /src/web_stage/html/ai/ && \
    cp -a /src/map_site/nginx/. /src/web_stage/etc_nginx/ants-map-pages/ && \
    cp -a /src/docker_nginx/nginx.conf /src/web_stage/etc_nginx/conf.d/default.conf && \
    cp -a /src/docker_nginx/trusted-proxies.conf /src/web_stage/etc_nginx/ants-trusted-proxies/proxies.conf && \
    cp -a /src/docker_nginx/web-log.sh /src/web_stage/etc_nginx/ants-web-log.sh && \
    chmod 0755 \
        /src/web_stage/html/assets/ui_3d/emojis \
        /src/web_stage/html/assets/ui_3d/lobby_art \
        /src/web_stage/html/assets/ui_3d/map_previews_3d \
        /src/web_stage/html/front \
        /src/web_stage/html/mapmaker_atlas_3d

# =============================================================================
# Stage 5: High-Performance Lightweight Nginx Web Server
# =============================================================================
# Pinned by tag and digest, like the base image of the first stage.
FROM nginx:alpine@sha256:25a0ee122bb000ec1286aa01f6dd34c8e01fb1a2c730e723398c513093cdc2c8 AS runner

# Copy 3D community previews and map .LVL files outside the web root (served via /maps/previews/, /maps/previews_3d/, and /maps/files/)
COPY --from=ant-models /src/community_previews_3d/ /srv/community-maps/previews/
COPY --from=web-stage /src/web_stage/srv_maps_files/ /srv/community-maps/files/

# Copy compiled WebAssembly artifacts atomically in a single layer
COPY --from=builder /src/build_web/src/ants_app/index.* /usr/share/nginx/html/

# Copy the assembled allowlisted static web root and Nginx configuration in two clean layers (overwrites stock nginx index.html and 50x.html)
COPY --from=web-stage /src/web_stage/html/ /usr/share/nginx/html/
COPY --from=web-stage /src/web_stage/etc_nginx/ /etc/nginx/

# The game page also answers at a path of its own, play.html (a copy of index.html). Content-hashed immutable paths (/assets/<sha8>/index.{data,wasm,js}{,.gz}) are hardlinked beside /index.* for long-lived browser/CDN caching, and nginx's main error_log/access_log are redirected so SIGUSR1 log rotation never tries to chown /var/log/nginx/{error,access}.log under cap_drop ALL without DAC_OVERRIDE.
RUN cp /usr/share/nginx/html/index.html /usr/share/nginx/html/play.html && \
    cd /usr/share/nginx/html && \
    for f in index.data index.wasm index.js; do \
        h=$(sha256sum "$f" | cut -c1-8) && \
        mkdir -p "assets/$h" && \
        ln "$f" "assets/$h/$f" && \
        test -s "assets/$h/$f" && \
        if [ -f "$f.gz" ]; then ln "$f.gz" "assets/$h/$f.gz" && test -s "assets/$h/$f.gz"; fi || exit 1; \
    done && \
    sed -i 's|/var/log/nginx/error.log|stderr|; s|access_log  /var/log/nginx/access.log  main;|access_log  off;|' /etc/nginx/nginx.conf

EXPOSE 80

HEALTHCHECK --interval=10s --timeout=3s --start-period=3s --retries=3 \
    CMD wget -q -O /dev/null http://127.0.0.1/healthz || exit 1

CMD ["sh", "/etc/nginx/ants-web-log.sh", "/docker-entrypoint.sh", "nginx", "-g", "daemon off;"]
