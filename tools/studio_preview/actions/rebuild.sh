set -eu
cd "$(dirname "$0")/.."
mkdir -p actions/out actions/p911/game
node actions/p911/token.mjs
node actions/build.mjs worker fire thief combat swimmer bomber >actions/build.log
node actions/validate.cjs >actions/valid.log
node actions/cues.mjs >actions/cues.log
bash actions/stage.sh
cat actions/cues.log
