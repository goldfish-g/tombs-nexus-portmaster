#include "api.h"

#include "net.h"
#include "util.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_SERVER "https://tombs.nexus"

const char *Api_Server(void)
{
    const char *const server = getenv("NEXUS_SERVER");
    return server != NULL && server[0] != '\0' ? server : DEFAULT_SERVER;
}

char *Api_Url(const char *const path)
{
    if (strncmp(path, "https://", 8) == 0 || strncmp(path, "http://", 7) == 0) {
        return xstrdup(path);
    }
    return xasprintf("%s%s", Api_Server(), path);
}

static void set_error(API_ERROR *const error, const char *const fmt, const char *const detail)
{
    if (error != NULL) {
        snprintf(error->message, sizeof(error->message), fmt, detail);
    }
}

// Explains a failed answer: the server's own message when it sent one.
static void explain(const NET_RESPONSE *const response, API_ERROR *const error)
{
    if (response->status == 0) {
        set_error(error, "Cannot reach the server: %s", response->error);
        return;
    }
    cJSON *const json = response->body ? cJSON_Parse(response->body) : NULL;
    const cJSON *const message = cJSON_GetObjectItemCaseSensitive(json, "message");
    if (cJSON_IsString(message)) {
        set_error(error, "%s", message->valuestring);
    } else {
        char status[32];
        snprintf(status, sizeof(status), "%ld", response->status);
        set_error(error, "The server answered %s.", status);
    }
    cJSON_Delete(json);
}

static cJSON *request_json(
    const char *const method, const char *const path, const char *const body,
    API_ERROR *const error)
{
    char *const url = Api_Url(path);
    NET_RESPONSE response;
    const bool sent = Net_Request(method, url, body, &response);
    free(url);
    cJSON *json = NULL;
    if (sent && response.status >= 200 && response.status < 300) {
        json = cJSON_Parse(response.body ? response.body : "");
        if (json == NULL) {
            set_error(error, "%s", "The server sent something unreadable.");
        }
    } else {
        explain(&response, error);
    }
    Net_FreeResponse(&response);
    return json;
}

static char *string_of(const cJSON *const object, const char *const key)
{
    const cJSON *const item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) ? xstrdup(item->valuestring) : NULL;
}

bool Api_ParseCatalog(const char *const text, CATALOG *const catalog)
{
    memset(catalog, 0, sizeof(*catalog));
    cJSON *const json = cJSON_Parse(text);
    const cJSON *const entries = cJSON_GetObjectItemCaseSensitive(json, "entries");
    if (!cJSON_IsArray(entries)) {
        cJSON_Delete(json);
        return false;
    }
    catalog->games = xcalloc((size_t)cJSON_GetArraySize(entries), sizeof(GAME));
    const cJSON *entry;
    cJSON_ArrayForEach(entry, entries)
    {
        GAME game = {
            .id = string_of(entry, "id"),
            .mod = string_of(entry, "mod"),
            .name = string_of(entry, "name"),
            .url = string_of(entry, "url"),
        };
        const cJSON *const engine = cJSON_GetObjectItemCaseSensitive(entry, "engine");
        const cJSON *const size = cJSON_GetObjectItemCaseSensitive(entry, "sizeBytes");
        const cJSON *const access = cJSON_GetObjectItemCaseSensitive(entry, "access");
        const cJSON *const unlocked = cJSON_GetObjectItemCaseSensitive(entry, "unlocked");
        game.engine = cJSON_IsNumber(engine) ? engine->valueint : 0;
        game.size = cJSON_IsNumber(size) ? (int64_t)size->valuedouble : 0;
        game.free = cJSON_IsString(access) && !strcmp(access->valuestring, "free");
        game.unlocked = cJSON_IsTrue(unlocked);
        // Only what a directory name and --mod can safely carry.
        if (game.id && game.mod && game.name && game.url
            && is_safe_relative_path(game.mod) && !strchr(game.mod, '/')
            && is_safe_relative_path(game.id) && !strchr(game.id, '/')) {
            catalog->games[catalog->count++] = game;
        } else {
            free(game.id);
            free(game.mod);
            free(game.name);
            free(game.url);
        }
    }
    cJSON_Delete(json);
    return true;
}

void Api_FreeCatalog(CATALOG *const catalog)
{
    for (int i = 0; i < catalog->count; i++) {
        free(catalog->games[i].id);
        free(catalog->games[i].mod);
        free(catalog->games[i].name);
        free(catalog->games[i].url);
    }
    free(catalog->games);
    memset(catalog, 0, sizeof(*catalog));
}

bool Api_FetchCatalog(char **const json_text, API_ERROR *const error)
{
    cJSON *const json = request_json("GET", "/api/catalog", NULL, error);
    if (json == NULL) {
        return false;
    }
    *json_text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    return *json_text != NULL;
}

bool Api_FetchMe(char **const name, API_ERROR *const error)
{
    *name = NULL;
    cJSON *const json = request_json("GET", "/api/me", NULL, error);
    if (json == NULL) {
        return false;
    }
    const cJSON *const accounts = cJSON_GetObjectItemCaseSensitive(json, "accounts");
    const cJSON *account;
    cJSON_ArrayForEach(account, accounts)
    {
        const cJSON *const provider = cJSON_GetObjectItemCaseSensitive(account, "provider");
        if (cJSON_IsString(provider) && !strcmp(provider->valuestring, "steam")) {
            *name = string_of(account, "name");
            break;
        }
    }
    cJSON_Delete(json);
    return true;
}

bool Api_PairStart(char **const url, char **const state, API_ERROR *const error)
{
    cJSON *const json = request_json("POST", "/api/auth/steam/start", "{}", error);
    if (json == NULL) {
        return false;
    }
    *url = string_of(json, "url");
    *state = string_of(json, "state");
    cJSON_Delete(json);
    if (*url == NULL || *state == NULL) {
        free(*url);
        free(*state);
        set_error(error, "%s", "The server did not start a sign-in.");
        return false;
    }
    return true;
}

PAIR_STATUS Api_PairPoll(
    const char *const state, char **const token, char **const name,
    API_ERROR *const error)
{
    *token = NULL;
    *name = NULL;
    // The state is base64url, so it needs no escaping.
    char *const url = xasprintf("%s/api/auth/poll?state=%s", Api_Server(), state);
    NET_RESPONSE response;
    const bool sent = Net_Request("GET", url, NULL, &response);
    free(url);
    if (!sent || response.status != 200) {
        explain(&response, error);
        Net_FreeResponse(&response);
        // A dropped connection is worth asking again.
        return sent ? PAIR_FAILED : PAIR_PENDING;
    }

    PAIR_STATUS result = PAIR_FAILED;
    cJSON *const json = cJSON_Parse(response.body ? response.body : "");
    const cJSON *const status = cJSON_GetObjectItemCaseSensitive(json, "status");
    if (cJSON_IsString(status) && !strcmp(status->valuestring, "pending")) {
        result = PAIR_PENDING;
    } else if (cJSON_IsString(status) && !strcmp(status->valuestring, "done")) {
        if (response.session != NULL && response.session[0] != '\0') {
            *token = xstrdup(response.session);
            const cJSON *const me = cJSON_GetObjectItemCaseSensitive(json, "me");
            const cJSON *const accounts = cJSON_GetObjectItemCaseSensitive(me, "accounts");
            const cJSON *const first = cJSON_GetArrayItem(accounts, 0);
            *name = string_of(first, "name");
            result = PAIR_DONE;
        } else {
            set_error(error, "%s", "The server finished the sign-in without a session.");
        }
    } else {
        const cJSON *const message = cJSON_GetObjectItemCaseSensitive(json, "message");
        set_error(
            error, "%s",
            cJSON_IsString(message) ? message->valuestring : "The sign-in failed.");
    }
    cJSON_Delete(json);
    Net_FreeResponse(&response);
    return result;
}
