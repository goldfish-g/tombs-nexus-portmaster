#!/bin/bash
# Makes the packages of a release, and publishes them on GitHub.
#   tools/release.sh <trx zip>    build into out/release: the launcher, the TRX
#                                 port's package beside it, their checksums and
#                                 the release's text
#   tools/release.sh notes        write the release's text anew
#   tools/release.sh publish "<consoles>"
#                                 publish what is in out/release, naming the
#                                 consoles it was tried on
#
# <trx zip> is what tools/portmaster/release.sh made in the TRX repository.
# Publish that release first: the text links to it.
set -euo pipefail

REPO=goldfish-g/tombs-nexus-portmaster

cd "$(dirname "$0")/.."
VERSION=$(cat VERSION)
ZIP="tombs-nexus-portmaster-$VERSION.zip"
OUT=out/release

# The release's text: the notes, and the README's instructions as they are now,
# so that a change of words does not need a new package.
write_notes() {
    local commit trx_tag
    commit=$(cat "$OUT/commit")
    # trx-portmaster-1.13-r1.zip is release portmaster-1.13-r1 over there.
    trx_tag=$(basename "$OUT"/trx-portmaster-*.zip .zip)
    {
        sed "s|@TRX_TAG@|${trx_tag#trx-}|" release-notes.md
        sed -n '/^<!-- instructions -->$/,/^<!-- \/instructions -->$/p' README.md | grep -v '^<!-- /\?instructions -->$'
        printf '\n## Source\n\nBuilt from commit [%s](https://github.com/%s/tree/%s); the TRX package names its own. Each package holds the licenses of what is inside in its `licenses` folder.\n' \
            "${commit:0:9}" "$REPO" "$commit"
    } > "$OUT/notes.md"
}

if [ "${1:-}" = notes ]; then
    write_notes
    exit
fi

if [ "${1:-}" = publish ]; then
    write_notes
    NOTES=$(sed "s|@TRIED_ON@|${2:?name the consoles it was tried on}|" "$OUT/notes.md")
    (cd "$OUT" && sha256sum -c ./*.sha256)
    gh release create "v$VERSION" "$OUT"/*.zip "$OUT"/*.sha256 --repo "$REPO" \
        --target "$(cat "$OUT/commit")" --title "Tombs Nexus $VERSION for PortMaster handhelds" \
        --notes "$NOTES"
    exit
fi

TRX_ZIP=${1:?usage: release.sh <trx zip> | notes | publish <consoles>}
if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
    echo "Commit your changes first: the package names its source." >&2
    exit 1
fi
tools/build.sh
mkdir -p "$OUT"
rm -f "$OUT"/*
cp out/tombsnexus.zip "$OUT/$ZIP"
cp "$TRX_ZIP" "$OUT/"
(cd "$OUT" && for zip in *.zip; do sha256sum "$zip" > "$zip.sha256"; done)
git rev-parse HEAD > "$OUT/commit"
write_notes
ls -l "$OUT"
