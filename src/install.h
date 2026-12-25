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
#include <stdint.h>

typedef struct {
    char message[256];
} INSTALL_ERROR;

// Unpacks a game archive, whose paths start with games/, into root.
// progress gets the share done, 0 to 1000; a non-zero answer stops it. dirs
// gets the directories it wrote into, one per line, to mark it installed with.
bool Install_Archive(
    const char *zip_path, const char *root, int (*progress)(int share),
    char **dirs, INSTALL_ERROR *error);

// Brings root's copy of the TRX port's files up to date.
bool Install_MirrorTrx(const char *trx_dir, const char *root, INSTALL_ERROR *error);

// Marks a game installed, with the directories its archive wrote into, or
// says whether it is.
bool Install_MarkInstalled(const char *data_dir, const char *id, const char *dirs);
bool Install_IsInstalled(const char *data_dir, const char *id);

// Takes a game's files off the card: what its archive brought, what TRX cached
// of it and what is left of its download. Profiles stay, with their saves and
// settings, and so do files another installed game brought too: The Golden
// Mask's archive holds Tomb Raider II's music.
bool Install_Uninstall(const char *data_dir, const char *id, const char *mod);
// The room uninstalling it would free, in bytes.
int64_t Install_UninstallSize(const char *data_dir, const char *id, const char *mod);
