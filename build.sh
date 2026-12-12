#!/bin/sh
# Builds chessds.nds using the official BlocksDS Docker image.
# Usage: ./build.sh [make arguments]
set -e
IMAGE=skylyrac/blocksds:slim-latest
exec docker run --rm -v "$(pwd)":/work -w /work -u "$(id -u):$(id -g)" "$IMAGE" \
    make BLOCKSDS=/opt/wonderful/thirdparty/blocksds/core -j"$(nproc)" "$@"
