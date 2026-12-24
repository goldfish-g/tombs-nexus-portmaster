#pragma once

// Profiles and cloud saves, as the Tombs Nexus web app keeps them
// (trx-suite's src/cloud): a profile is one set of saves for a game, the same
// on every device of the Steam account it is synced with.
//
// On the card, under the data directory:
//   profiles/<id>/profile.json        what the cloud knows of it, and which
//                                     cloud it is linked to
//   profiles/<id>/<mod>/saves/...     TRX's saves, TRX_SAVES_DIR when playing
//                                     <mod>; the cloud names these files by
//                                     their path from <mod>/, saves/<mod>/...
//   profiles/<id>/<mod>/cloud-base.json  what this device and the cloud last
//                                     agreed the saves were
//   profiles/<id>/<mod>/cfg/...       the settings TRX plays <mod> with for
//                                     this profile (settings.h); like the web
//                                     app's, they stay on the device
//
// The calls that reach the server block; make them from a task.

#include "api.h"

#include <stdbool.h>

typedef struct {
    char *id;
    char *name;
    // When it was last played, or made, for sorting: ISO 8601.
    char *when;
    bool played;
    // Whether it is synced with a cloud.
    bool synced;
} PROFILE_ITEM;

typedef struct {
    PROFILE_ITEM *items;
    int count;
} PROFILE_LIST;

// The profiles that play a game (its catalog mod), the one played last first.
PROFILE_LIST Cloud_ListProfiles(const char *data_dir, const char *title);
void Cloud_FreeProfiles(PROFILE_LIST *list);

// Makes a profile for a game on this device; NULL when the card refuses.
char *Cloud_CreateProfile(const char *data_dir, const GAME *game, const char *name);

// Notes that the profile is being played now.
bool Cloud_MarkPlayed(const char *data_dir, const char *id);

// Renames a profile; the cloud hears of it at the next sync.
bool Cloud_RenameProfile(const char *data_dir, const char *id, const char *name);

// Deletes a profile and its saves from the card. One synced with a cloud is
// kept as a marker until the next sync deletes it there too, so a profile
// deleted offline does not come back from the cloud.
bool Cloud_DeleteProfile(const char *data_dir, const char *id);

// Where TRX keeps the profile's saves when it plays mod.
char *Cloud_SavesDir(const char *data_dir, const char *id, const char *mod);
// Where the profile keeps the settings TRX plays mod with.
char *Cloud_SettingsDir(const char *data_dir, const char *id, const char *mod);

typedef struct {
    // Whether the server could not be reached at all.
    bool offline;
    // Profiles whose saves did not sync.
    int failed;
    char message[256];
} CLOUD_RESULT;

// Syncs every profile of this device with the cloud of the signed-in account:
// profiles go up, the cloud's come down, saves merge both ways.
bool Cloud_Sync(const char *data_dir, CLOUD_RESULT *result);
