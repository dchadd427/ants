set -eu
build/studio_check exports/*.glb >check.log
tail -1 check.log
