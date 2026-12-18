#pragma once

// Where the launcher keeps its games, and how they get there.
//
// data/trx/ is the tree TRX is pointed at: games/ (TRX_GAMES_DIR) and cfg/
// (TRX_CONFIG_DIR). The TRX port's own files under those two are mirrored in
// from the installed port, as its ship-files.txt lists them, and the games'
// archives unpack beside them. The engine itself, its scripts and modules
// stay in the port's directory.

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char message[256];
} INSTALL_ERROR;

// Unpacks a game archive, whose paths start with games/, into root.
// progress gets the share done, 0 to 1000; a non-zero answer stops it.
bool Install_Archive(
    const char *zip_path, const char *root, int (*progress)(int share),
    INSTALL_ERROR *error);

// Brings root's copy of the TRX port's files up to date.
bool Install_MirrorTrx(const char *trx_dir, const char *root, INSTALL_ERROR *error);

// Marks a game installed, or says whether it is.
bool Install_MarkInstalled(const char *data_dir, const char *id);
bool Install_IsInstalled(const char *data_dir, const char *id);
