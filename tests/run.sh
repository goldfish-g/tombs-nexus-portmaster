#!/bin/bash
# Runs the tests in a container, on the machine at hand, with the address and
# undefined behaviour sanitizers. Uses docker, or podman when there is no
# docker; NEXUS_MOUNT as for tools/build.sh.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=localhost/tombs-nexus-test:1
ENGINE=$(command -v docker || command -v podman)

if ! "$ENGINE" image inspect "$IMAGE" > /dev/null 2>&1; then
    "$ENGINE" build -t "$IMAGE" -f "$ROOT/tests/Dockerfile" "$ROOT/tests"
fi

"$ENGINE" run --rm --network none -v "${NEXUS_MOUNT:-$ROOT}:/app:ro" -w /app "$IMAGE" \
    sh -ec 'gcc -std=gnu11 -D_GNU_SOURCE -g -O1 -fsanitize=address,undefined \
            -fno-sanitize-recover=undefined -Wall -Wextra -Wno-unused-parameter \
            -Wno-format-truncation -Itests -I/usr/include/cjson \
            -o /tmp/cloud tests/cloud.c src/util.c -lcjson
        mkdir /tmp/cards
        /tmp/cloud /tmp/cards'
