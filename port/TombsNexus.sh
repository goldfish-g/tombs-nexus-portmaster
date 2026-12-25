#!/bin/bash
# PORTMASTER: tombsnexus.zip, TombsNexus.sh
# Tombs Nexus: signs in, downloads games and plays them with the TRX port.
#
# The launcher and TRX take turns: the launcher exits naming the game to
# play, this script runs TRX on it, and when TRX quits the launcher comes
# back. Only one of them holds the screen at a time.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

controlfolder="/roms/ports/PortMaster"
[ -d "/opt/system/Tools/PortMaster/" ] && controlfolder="/opt/system/Tools/PortMaster"
[ -d "/opt/tools/PortMaster/" ] && controlfolder="/opt/tools/PortMaster"
[ -d "$XDG_DATA_HOME/PortMaster/" ] && controlfolder="$XDG_DATA_HOME/PortMaster"

# shellcheck source=/dev/null
source "$controlfolder/control.txt"
[ -f "$controlfolder/mod_${CFW_NAME}.txt" ] && source "$controlfolder/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/tombsnexus"
TRXDIR="/$directory/ports/trx"
DATA="$GAMEDIR/data"
NEXT="$DATA/next-game"
mkdir -p "$DATA"
cd "$GAMEDIR"

# Tombs Nexus keeps games, settings and saves of its own, apart from what TRX
# alone uses. TRX's own files are linked into $DATA/trx, its home here, so it
# never reads the saves the TRX port keeps in its directory.
export TRX_DIR="$DATA/trx"
export TRX_CONFIG_DIR="$DATA/trx/cfg"
export TRX_GAMES_DIR="$DATA/trx/games"
export TRX_CACHE_DIR="$DATA/trx/cache"
export TRX_SCREENSHOTS_DIR="$DATA/screenshots"
mkdir -p "$TRX_CONFIG_DIR" "$TRX_GAMES_DIR" "$TRX_CACHE_DIR" "$TRX_SCREENSHOTS_DIR"

for program in "$GAMEDIR/nexus" "$TRXDIR/TRX"; do
    [ ! -e "$program" ] || [ -x "$program" ] || $ESUDO chmod +x "$program"
done

# Neither program needs gptokeyb: both read the controller through SDL.
pm_platform_helper "$GAMEDIR/nexus"
: > "$GAMEDIR/nexus.log"
while :; do
    "$GAMEDIR/nexus" \
        --data "$DATA" \
        --trx "$TRXDIR" \
        --out "$NEXT" \
        --font "$GAMEDIR/Alegreya.ttf" \
        --ca "$GAMEDIR/cacert.pem" \
        >> "$GAMEDIR/nexus.log" 2>&1
    [ $? -eq 0 ] && [ -s "$NEXT" ] || break
    # The game to play, and where the profile it plays keeps its saves.
    mod=$(sed -n 1p "$NEXT")
    saves=$(sed -n 2p "$NEXT")
    rm -f "$NEXT"
    mkdir -p "$saves"
    (cd "$TRX_DIR" && TRX_SAVES_DIR="$saves" "$TRXDIR/TRX" --mod "$mod") > "$GAMEDIR/trx.log" 2>&1
    # When the game ended, for the minutes played in the anonymous stats.
    date +%s > "$DATA/stats-played-until"
done
pm_finish
