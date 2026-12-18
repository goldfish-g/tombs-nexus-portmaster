#!/bin/bash
# Builds the launcher in its container and packages the port as
# out/tombsnexus.zip. Uses docker, or podman when there is no docker.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=localhost/tombs-nexus-build:2
ENGINE=$(command -v docker || command -v podman)
USERNS=()
[[ $ENGINE == *podman ]] && USERNS=(--userns=keep-id)

if ! "$ENGINE" image inspect "$IMAGE" > /dev/null 2>&1; then
    "$ENGINE" build -t "$IMAGE" -f "$ROOT/docker/Dockerfile" "$ROOT"
fi

"$ENGINE" run --rm "${USERNS[@]}" -v "$ROOT:/app" -w /app "$IMAGE" \
    sh -c 'make -j"$(nproc)" && rm -rf build/package && mkdir -p build/package/tombsnexus/licenses \
        && cp port/TombsNexus.sh build/package/ \
        && cp port/tombsnexus/* build/package/tombsnexus/ \
        && $STRIP -o build/package/tombsnexus/nexus build/nexus \
        && cp /ext/share/Alegreya.ttf /ext/share/cacert.pem build/package/tombsnexus/ \
        && cp /ext/share/OFL.txt build/package/tombsnexus/licenses/Alegreya-OFL.txt \
        && cp LICENSE build/package/tombsnexus/licenses/TombsNexus-LICENSE.txt'

mkdir -p "$ROOT/out"
rm -f "$ROOT/out/tombsnexus.zip"
(cd "$ROOT/build/package" && zip -qr "$ROOT/out/tombsnexus.zip" TombsNexus.sh tombsnexus)
echo "out/tombsnexus.zip md5: $(md5sum "$ROOT/out/tombsnexus.zip" | cut -d' ' -f1)"
