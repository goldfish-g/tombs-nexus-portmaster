#pragma once

// What the launcher tells stats.tombs.nexus, as the web app does (trx-suite's
// shared/stats.ts): a visit, an install, minutes of play. Nothing in it names
// the player or the console. Reports wait in an outbox on the card until the
// server has them, so play offline counts once the console is back online.

#include <stdbool.h>

void Stats_Init(const char *data_dir);
void Stats_Shutdown(void);

// The launcher opened: a visit from a handheld console, with a controller.
void Stats_Open(void);
// A game or level finished installing: an official game's mod, or a
// TRCustoms level's id.
void Stats_InstallGame(const char *mod);
void Stats_InstallLevel(int level_id);

// TRX is about to play: mod is an official game's, or anything else for a
// custom level, with TRCustoms' id or 0.
void Stats_StartPlay(const char *mod, int level_id);
// The launcher is back: turns the play TRX finished into minutes. The port's
// script notes when TRX quit; a game that never quit (the console went off)
// counts nothing, as nobody knows for how long it was played.
void Stats_EndPlay(void);

// Sends what waits, a batch at a time. Blocks: call it from a task.
void Stats_Flush(void);
