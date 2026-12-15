#!/bin/bash
# Run after the Studio action models have passed the viewer checks.
# Builds a separate app here. Never writes the user's Desktop copy.
set -euo pipefail
cd "$(dirname "$0")"
node mesh.mjs >mesh.log
bash compile.sh
bash test.sh
for p in exports/*.glb; do node space.mjs "$p"; done >contact-check.log
if grep -v ' {}$' contact-check.log; then echo 'Check grip and leg clearance' >&2; exit 1; fi
python3 package.py
codesign --verify --strict --deep "Ants Studio Preview.app"
