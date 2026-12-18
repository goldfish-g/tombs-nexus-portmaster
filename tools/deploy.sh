#!/bin/bash
# Installs out/tombsnexus.zip on a device over SSH, keeping its data/.
#   tools/deploy.sh root@192.168.1.110        install
#   tools/deploy.sh root@192.168.1.110 log    show the last run's logs
# DEPLOY_SSH_OPTS adds ssh options, such as -o HostKeyAlias=muos.local.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
HOST=${1:?usage: deploy.sh user@host [log]}
ACTION=${2:-install}
# shellcheck disable=SC2206
SSH=(ssh -o BatchMode=yes -o ConnectTimeout=10 ${DEPLOY_SSH_OPTS:-} "$HOST")

remote_root=$("${SSH[@]}" 'for d in /mnt/union /mnt/sdcard /mnt/mmc /roms; do [ -d "$d/ports" ] && { echo "$d"; exit; }; done')
[ -n "$remote_root" ] || { echo "no ports directory on $HOST" >&2; exit 1; }
launchers=$("${SSH[@]}" "[ -d '$remote_root/ROMS/Ports' ] && echo '$remote_root/ROMS/Ports' || echo '$remote_root/ports'")

if [ "$ACTION" = log ]; then
    "${SSH[@]}" "cd '$remote_root/ports/tombsnexus' && echo '--- nexus.log' && cat nexus.log; echo '--- trx.log (tail)' && tail -40 trx.log 2>/dev/null"
    exit
fi

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
unzip -q "$ROOT/out/tombsnexus.zip" -d "$stage"
echo "Installing to $HOST:$remote_root/ports/tombsnexus"
tar --owner=0 --group=0 --numeric-owner -C "$stage" -cf - tombsnexus \
    | "${SSH[@]}" "tar -xf - -C '$remote_root/ports'"
"${SSH[@]}" "cat > '$launchers/TombsNexus.sh' && chmod +x '$launchers/TombsNexus.sh'" < "$stage/TombsNexus.sh"
# PortMaster's installer would put the art into muOS's catalogue, named after
# the launcher; installing around it means doing the same.
catalogue='/run/muos/storage/info/catalogue/External - Ports'
"${SSH[@]}" "[ -d '$catalogue' ]" || catalogue="$remote_root/MUOS/info/catalogue/External - Ports"
for art in box:cover.png preview:screenshot.png; do
    "${SSH[@]}" "mkdir -p '$catalogue/${art%%:*}' && cat > '$catalogue/${art%%:*}/TombsNexus.png'" \
        < "$stage/tombsnexus/${art#*:}"
done
"${SSH[@]}" "sync"
echo "Installed $(md5sum "$ROOT/out/tombsnexus.zip" | cut -d' ' -f1). Launch it from Ports."
