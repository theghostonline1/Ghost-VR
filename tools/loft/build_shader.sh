#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
cd "$(dirname "$0")/../.."
mkdir -p engine/out/loft-shaders
docker run --rm --pull=never --platform linux/amd64 --network=none \
    -v "$PWD/tools/shaders:/src/tools/shaders:ro" \
    -v "$PWD/engine/shaders/agc:/src/engine/shaders/agc" \
    -v "$PWD/engine/out/loft-shaders:/src/out" \
    -w /src ps5vr-amdllpc:latest python3 /src/tools/shaders/build_agc_pipes.py \
    --output-dir /src/out /src/engine/shaders/agc/loft.pipe
