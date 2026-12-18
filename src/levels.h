#pragma once

// Custom levels from TRCustoms, as the Tombs Nexus server offers them
// (trx-suite's server/src/trcustoms.ts and packages.ts): browsing, a level's
// details, and its package, which the server converts for TRX.
//
// Installed levels are kept as levels/<mod>.json in the data directory,
// with what TRCustoms said of them, and their files in trx/games/<mod>/.
// The calls that reach the server block; make them from a task.

#include "api.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int id;
    char *name;
    // 1-3, or 0 for an engine TRX does not play.
    int game;
    char *authors;
    char *difficulty;
    char *duration;
    char *rating;
    char *cover;
    char *release;
    int downloads;
    int64_t size;
    // Why TRX cannot play it, when the server found so; NULL otherwise.
    char *unplayable;
    // The level as the server sent it, which the cloud keeps as its summary.
    char *json;
} LEVEL;

typedef struct {
    LEVEL *items;
    int count;
    int page;
    int pages;
    int total;
} LEVEL_LIST;

typedef enum {
    SORT_NEWEST,
    SORT_RATING,
    SORT_DOWNLOADS,
    SORT_NAME,
    SORT_COUNT,
} LEVEL_SORT;

const char *Levels_SortName(LEVEL_SORT sort);

// One page of TRCustoms' levels for a game (1-3), appended to list.
bool Levels_FetchPage(int game, int page, LEVEL_SORT sort, const char *search, LEVEL_LIST *list, API_ERROR *error);
void Levels_FreeList(LEVEL_LIST *list);
void Levels_Free(LEVEL *level);
LEVEL Levels_Copy(const LEVEL *level);
// A level from the JSON the server or the cloud gave for it.
bool Levels_FromJson(const char *json, LEVEL *level);

typedef struct {
    // Plain text, from TRCustoms' markup.
    char *description;
    char **screenshots;
    int screenshot_count;
    char *tags;
} LEVEL_DETAILS;

bool Levels_FetchDetails(int id, LEVEL_DETAILS *details, API_ERROR *error);
void Levels_FreeDetails(LEVEL_DETAILS *details);

typedef enum {
    PACKAGE_QUEUED,
    PACKAGE_CONVERTING,
    PACKAGE_READY,
    PACKAGE_UNPLAYABLE,
    PACKAGE_FAILED,
} PACKAGE_STATE;

typedef struct {
    PACKAGE_STATE state;
    char mod[96];
    char url[256];
    int64_t size;
    int engine;
    int file_id;
    int version;
    int position;
    char message[256];
} PACKAGE_STATUS;

// Asks the server for a level's package; mod and title NULL for its own.
bool Levels_RequestPackage(int id, const char *mod, const char *title, PACKAGE_STATUS *status, API_ERROR *error);

// A picture from the server, scaled to fit within max_w x max_h: RGBA.
typedef struct {
    uint8_t *rgba;
    int width;
    int height;
} PICTURE;

bool Levels_FetchPicture(const char *path, int max_w, int max_h, PICTURE *picture);
void Levels_FreePicture(PICTURE *picture);

// ---------------------------------------------------------- installed

typedef struct {
    char *mod;
    char *name;
    int engine;
    // TRCustoms' id, or 0 for none.
    int level_id;
    bool installed;
    // What TRCustoms said, for the card; may be empty.
    LEVEL summary;
} MY_LEVEL;

typedef struct {
    MY_LEVEL *items;
    int count;
} MY_LEVELS;

// The levels installed here, then those the cloud lists that are not.
MY_LEVELS Levels_ListMine(const char *data_dir);
void Levels_FreeMine(MY_LEVELS *levels);

// Notes an installed level, with what the server said of it.
bool Levels_SaveInstalled(const char *data_dir, const PACKAGE_STATUS *package, const char *name,
                          int level_id, const char *summary_json);

// Tells the cloud of a level installed here, so other devices list it.
bool Levels_PutCloud(const char *data_dir, const char *mod, bool restore);

// A level as a game of the catalog, for playing and profiles: free with Api's
// fields freed by the caller.
GAME Levels_AsGame(const MY_LEVEL *level);
