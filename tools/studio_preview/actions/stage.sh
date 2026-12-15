set -eu
d='../Treasure Eight/Art'
python3 actions/view.py
node_modules/.bin/esbuild viewer.js --bundle --minify --platform=browser --loader:.png=dataurl --outfile="$d/orbit.js" --banner:js="/*! $(cat node_modules/three/LICENSE) */"
cp actions/out/*.glb "$d/"
cp rig/out/{digger,medic,ranger}.glb "$d/"
