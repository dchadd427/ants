#!/usr/bin/env bash
# Private pre-build hook invoked by build_web.sh and start_game.sh when present in the working repository:
# builds the deterministic ANTS3DPK v1 3D model packs into assets/models_3d/ if missing or stale vs tools/ant_models/.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NEEDS_BUILD=0
if [ ! -s "${SCRIPT_DIR}/assets/models_3d/manifest_3d.json" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/textures_3d.pack" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/ants_3d.pack" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/items_3d.pack" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/terrain_3d.pack" ]; then
    NEEDS_BUILD=1
elif [ -d "${SCRIPT_DIR}/tools/ant_models" ] && \
     [ -n "$(find "${SCRIPT_DIR}/tools/ant_models" \( -name '*.py' -o -name '*.glb' -o -name '*.png' \) -newer "${SCRIPT_DIR}/assets/models_3d/ants_3d.pack" -print -quit 2>/dev/null)" ]; then
    if python3 -c "import numpy" >/dev/null 2>&1; then
        NEEDS_BUILD=1
    else
        echo "==> Using committed 3D model packs (assets/models_3d; numpy not installed for rebuild)"
    fi
fi

if [ "$NEEDS_BUILD" -eq 1 ]; then
    echo "==> Building 3D model packs (assets/models_3d)..."
    (cd "${SCRIPT_DIR}" && python3 -m tools.ant_models.build_game_pack --out assets/models_3d --quiet)
fi
