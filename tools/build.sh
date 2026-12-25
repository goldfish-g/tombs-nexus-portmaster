#!/bin/bash
# Builds the launcher in its container and packages the port as
# out/tombsnexus.zip. Uses docker, or podman when there is no docker.
# Where the daemon runs on another machine, or outside this container,
# NEXUS_MOUNT names this directory as the daemon sees it.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=localhost/tombs-nexus-build:2
ENGINE=$(command -v docker || command -v podman)
USERNS=(--user "$(id -u):$(id -g)")
[[ $ENGINE == *podman ]] && USERNS=(--userns=keep-id)

if ! "$ENGINE" image inspect "$IMAGE" > /dev/null 2>&1; then
    "$ENGINE" build -t "$IMAGE" -f "$ROOT/docker/Dockerfile" "$ROOT"
fi

mkdir -p "$ROOT/build" "$ROOT/out"
# Which source the package was built from, as the GPL asks it to say.
cat > "$ROOT/build/SOURCE.txt" << EOF
Tombs Nexus $(cat "$ROOT/VERSION") for PortMaster handhelds
Source: https://github.com/goldfish-g/tombs-nexus-portmaster/tree/$(git -C "$ROOT" rev-parse HEAD)
EOF

"$ENGINE" run --rm "${USERNS[@]}" -v "${NEXUS_MOUNT:-$ROOT}:/app" -w /app "$IMAGE" \
    sh -ec 'make -j"$(nproc)"
        rm -rf build/package
        mkdir -p build/package
        cp port/TombsNexus.sh build/package/
        cp -r port/tombsnexus build/package/
        cp README.md build/package/tombsnexus/
        $STRIP -o build/package/tombsnexus/nexus build/nexus
        cp /ext/share/Alegreya.ttf /ext/share/cacert.pem build/package/tombsnexus/
        cp /ext/share/OFL.txt build/package/tombsnexus/licenses/Alegreya-OFL.txt
        cp LICENSE build/package/tombsnexus/licenses/TombsNexus-LICENSE.txt
        cp build/SOURCE.txt build/package/tombsnexus/licenses/
        chmod 755 build/package/TombsNexus.sh build/package/tombsnexus/nexus
        python3 tools/pack.py build/package out/tombsnexus.zip'

echo "out/tombsnexus.zip md5: $(md5sum "$ROOT/out/tombsnexus.zip" | cut -d' ' -f1)"
