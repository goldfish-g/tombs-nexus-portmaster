#pragma once

// The Tombs Nexus server's API (trx-suite's shared/api.ts), as the launcher
// uses it. The calls block; make them from a task.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char *id;
    // What TRX is told to play, --mod.
    char *mod;
    char *name;
    char *url;
    int engine;
    int64_t size;
    bool free;
    bool unlocked;
} GAME;

typedef struct {
    GAME *games;
    int count;
} CATALOG;

typedef struct {
    char message[256];
} API_ERROR;

// A request to the server whose answer is JSON: the parsed answer when it was
// 2xx, else NULL with the server's message in error. body is JSON or NULL.
struct cJSON;
struct cJSON *Api_Json(const char *method, const char *path, const char *body, API_ERROR *error);

// The server, https://tombs.nexus unless NEXUS_SERVER names another.
const char *Api_Server(void);

bool Api_ParseCatalog(const char *json, CATALOG *catalog);
void Api_FreeCatalog(CATALOG *catalog);
// The catalog as JSON, to parse and to keep for offline starts.
bool Api_FetchCatalog(char **json, API_ERROR *error);

// Who the session belongs to; *name is NULL when signed out.
bool Api_FetchMe(char **name, API_ERROR *error);

// Starts a Steam sign-in: the page to open, and the state to poll with.
bool Api_PairStart(char **url, char **state, API_ERROR *error);

typedef enum {
    PAIR_PENDING,
    PAIR_DONE,
    PAIR_FAILED,
} PAIR_STATUS;

// Asks whether the sign-in finished; when it did, *token is the session and
// *name the account's.
PAIR_STATUS Api_PairPoll(
    const char *state, char **token, char **name, API_ERROR *error);

// The full address of a path on the server, such as a catalog entry's url.
char *Api_Url(const char *path);
