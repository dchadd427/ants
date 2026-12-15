set -eu
src="${ANTS_SOURCE:?Set ANTS_SOURCE to the game checkout}"
python3 overlay.py "$src"
cmake -S "$src" -B build -DCMAKE_BUILD_TYPE=Release -DANTS_WERROR=ON -DCMAKE_PROJECT_INCLUDE="$PWD/local.cmake" >configure.log 2>&1
cmake --build build --target ants studio_launch studio_lineup studio_check -j8 >build4.log 2>&1
