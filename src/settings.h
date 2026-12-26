#pragma once

// The settings TRX plays a game with, kept as the web app keeps them
// (trx-suite's src/engine/settings.ts): each profile has its own for each
// game, and the settings a converted custom level came with, its builder's
// own (games/<mod>/starting_settings.json5), go over them once for each
// version of them. Those can be how the level is meant to play: Temple of
// Orca saves only at its crystals, and hides that setting from the menu.
//
// TRX keeps one settings file for each engine, cfg/TR<n>X.json5, which every
// game of that engine would share. So the profile's copy goes in its place
// before TRX starts, and comes back after TRX quits. A profile without settings
// starts from those the player had when all games shared them.
//
// A profile's first settings carry the language of the system too, as TRX picks
// that itself only while it has no settings file.

#include <stdbool.h>

// Puts the settings of a profile, kept in settings_dir, in TRX's place under
// root (data/trx) for playing mod on engine, with the game's starting
// settings laid over them where this profile has not had them yet. Notes in
// data_dir where they go back to once the game is over. False when the card
// refuses: the game would play with settings that are not its own.
bool Settings_HandOver(
    const char *data_dir, const char *root, const char *settings_dir, const char *mod, int engine);

// Brings the settings TRX played with back into the profile they were handed
// over for. Call it as the launcher starts, before any game is handed over.
void Settings_TakeBack(const char *data_dir);
