#!/bin/bash
# Makes the package of a release, and publishes it on GitHub.
#   tools/release.sh              build into out/release: the package, its
#                                 checksum and the release's text
#   tools/release.sh notes        write the release's text anew
#   tools/release.sh publish      publish it: as a pre-release while TRIED_ON is
#                                 empty, else as the latest release. Run again,
#                                 it changes the text and the mark, not the files
#
# The TRX port has releases of its own, made by tools/portmaster/release.sh in
# the TRX repository. The text links to TRX_TAG there, so publish that first.
set -euo pipefail

REPO=goldfish-g/tombs-nexus-portmaster
# Counts the packages made of one version. Each has a release of its own.
REVISION=r2
TRX_TAG=portmaster-1.13-r3
# The consoles this package was tried on; empty for a new one.
TRIED_ON="Anbernic RG34SP with muOS"

cd "$(dirname "$0")/.."
VERSION=$(cat VERSION)
TAG="v$VERSION-$REVISION"
ZIP="tombs-nexus-portmaster-$VERSION-$REVISION.zip"
OUT=out/release

# The release's text: the notes, and the README's instructions as they are now,
# so that a change of words does not need a new package.
write_notes() {
    local commit
    commit=$(cat "$OUT/commit")
    {
        sed -e "s|@TRX_TAG@|$TRX_TAG|" -e "s|@TRIED_ON@|${TRIED_ON:-not yet on a real console}|" release-notes.md
        sed -n '/^<!-- instructions -->$/,/^<!-- \/instructions -->$/p' README.md | grep -v '^<!-- /\?instructions -->$'
        printf '\n## Source\n\nBuilt from commit [%s](https://github.com/%s/tree/%s). The package holds the licenses of what is inside in `tombsnexus/licenses`.\n' \
            "${commit:0:9}" "$REPO" "$commit"
    } > "$OUT/notes.md"
}

case "${1:-build}" in
    build)
        if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
            echo "Commit your changes first: the package names its source." >&2
            exit 1
        fi
        tools/build.sh
        mkdir -p "$OUT"
        cp out/tombsnexus.zip "$OUT/$ZIP"
        (cd "$OUT" && sha256sum "$ZIP" > "$ZIP.sha256")
        git rev-parse HEAD > "$OUT/commit"
        write_notes
        ls -l "$OUT"
        ;;
    notes)
        write_notes
        ;;
    publish)
        write_notes
        MARK=(--prerelease=false --latest)
        [ -n "$TRIED_ON" ] || MARK=(--prerelease)
        if gh release view "$TAG" --repo "$REPO" > /dev/null 2>&1; then
            gh release edit "$TAG" --repo "$REPO" "${MARK[@]}" --notes-file "$OUT/notes.md"
            exit
        fi
        (cd "$OUT" && sha256sum -c "$ZIP.sha256")
        gh release create "$TAG" "$OUT/$ZIP" "$OUT/$ZIP.sha256" --repo "$REPO" "${MARK[@]}" \
            --target "$(cat "$OUT/commit")" --title "Tombs Nexus $VERSION for PortMaster handhelds ($REVISION)" \
            --notes-file "$OUT/notes.md"
        ;;
    *)
        echo "Unknown action: $1" >&2
        exit 1
        ;;
esac
