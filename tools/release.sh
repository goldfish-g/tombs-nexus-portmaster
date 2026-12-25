#!/bin/bash
# Makes the packages of a release, and publishes them on GitHub.
#   tools/release.sh <trx zip>    build into out/release: the launcher, the TRX
#                                 port's package beside it, their checksums and
#                                 the release's text
#   tools/release.sh publish      publish what is in out/release
#
# <trx zip> is what tools/portmaster/release.sh made in the TRX repository.
# Publish that release first: the text links to it.
set -euo pipefail

TRIED_ON="a muOS handheld"
REPO=goldfish-g/tombs-nexus-portmaster

cd "$(dirname "$0")/.."
VERSION=$(cat VERSION)
ZIP="tombs-nexus-portmaster-$VERSION.zip"
OUT=out/release

if [ "${1:-}" = publish ]; then
    (cd "$OUT" && sha256sum -c ./*.sha256)
    gh release create "v$VERSION" "$OUT"/*.zip "$OUT"/*.sha256 --repo "$REPO" \
        --target "$(cat "$OUT/commit")" --title "Tombs Nexus $VERSION for PortMaster handhelds" \
        --notes-file "$OUT/notes.md"
    exit
fi

TRX_ZIP=${1:?usage: release.sh <trx zip> | publish}
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
    echo "Commit your changes first: the package names its source." >&2
    exit 1
fi
tools/build.sh
rm -rf "$OUT"
mkdir -p "$OUT"
cp out/tombsnexus.zip "$OUT/$ZIP"
cp "$TRX_ZIP" "$OUT/"
(cd "$OUT" && for zip in *.zip; do sha256sum "$zip" > "$zip.sha256"; done)
git rev-parse HEAD > "$OUT/commit"
# trx-portmaster-1.13-r1.zip is release portmaster-1.13-r1 over there.
TRX_TAG=$(basename "$TRX_ZIP" .zip)
TRX_TAG=${TRX_TAG#trx-}
{
    sed "s|@TRIED_ON@|$TRIED_ON|; s|@TRX_TAG@|$TRX_TAG|" release-notes.md
    # The same instructions as in the README.
    sed -n '/^<!-- instructions -->$/,/^<!-- \/instructions -->$/p' README.md | grep -v '^<!-- /\?instructions -->$'
    printf '\n## Source\n\nBuilt from commit [%s](https://github.com/%s/tree/%s); the TRX package names its own. Each package holds the licenses of what is inside in its `licenses` folder.\n' \
        "$(git rev-parse --short=9 HEAD)" "$REPO" "$(git rev-parse HEAD)"
} > "$OUT/notes.md"
ls -l "$OUT"
