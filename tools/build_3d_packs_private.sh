#!/usr/bin/env bash
# Private pre-build hook invoked by build_web.sh when present in the working repository:
# builds the deterministic ANTS3DPK v1 3D model packs into assets/models_3d/ if missing.
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [ ! -s "${SCRIPT_DIR}/assets/models_3d/manifest_3d.json" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/textures_3d.pack" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/ants_3d.pack" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/items_3d.pack" ] || \
   [ ! -s "${SCRIPT_DIR}/assets/models_3d/terrain_3d.pack" ]; then
    echo "==> Building 3D model packs (assets/models_3d)..."
    (cd "${SCRIPT_DIR}" && python3 -m tools.ant_models.build_game_pack --out assets/models_3d --quiet)
fi
