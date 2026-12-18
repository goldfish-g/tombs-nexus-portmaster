#include "stats.h"

#include "api.h"
#include "net.h"
#include "util.h"

#include <SDL2/SDL.h>
#include <cJSON.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

// As the web app keeps: five hours of play, a minute an event.
#define MAX_KEPT 300
#define BATCH 50
// The server takes events from the last 30 days only.
#define MAX_AGE_MS (30LL * 24 * 60 * 60 * 1000)
// A clock before this was never set: the console has no battery-backed clock
// until it reaches the network, and events from 1970 are only refused.
#define CLOCK_SET_MS 1767225600000LL // 2026-01-01

static const char *const OFFICIAL[] = { "tr1", "tr1-ub", "tr2", "tr2-gm", "tr3", "tr3-la", "tr4" };

static struct {
    char *outbox;
    char *play;
    char *played_until;
    SDL_mutex *lock;
} m;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static cJSON *load(void)
{
    char *text = NULL;
    size_t size = 0;
    cJSON *events = read_file(m.outbox, &text, &size) ? cJSON_Parse(text) : NULL;
    free(text);
    if (!cJSON_IsArray(events)) {
        cJSON_Delete(events);
        events = cJSON_CreateArray();
    }
    return events;
}

static void keep(cJSON *const events)
{
    while (cJSON_GetArraySize(events) > MAX_KEPT) {
        cJSON_DeleteItemFromArray(events, 0);
    }
    if (cJSON_GetArraySize(events) == 0) {
        unlink(m.outbox);
        return;
    }
    char *const text = cJSON_PrintUnformatted(events);
    if (text != NULL) {
        write_file_atomic(m.outbox, text, strlen(text));
    }
    free(text);
}

// Puts an event in the outbox, stamped with when it happened.
static void report_at(cJSON *const event, const int64_t at)
{
    if (m.lock == NULL || at < CLOCK_SET_MS) {
        cJSON_Delete(event);
        return;
    }
    cJSON_AddNumberToObject(event, "at", (double)at);
    SDL_LockMutex(m.lock);
    cJSON *const events = load();
    cJSON_AddItemToArray(events, event);
    keep(events);
    cJSON_Delete(events);
    SDL_UnlockMutex(m.lock);
}

static cJSON *event_of(const char *const type)
{
    cJSON *const event = cJSON_CreateObject();
    cJSON_AddStringToObject(event, "type", type);
    return event;
}

void Stats_Init(const char *const data_dir)
{
    m.outbox = xasprintf("%s/stats-outbox.json", data_dir);
    m.play = xasprintf("%s/stats-play.json", data_dir);
    m.played_until = xasprintf("%s/stats-played-until", data_dir);
    m.lock = SDL_CreateMutex();
}

void Stats_Shutdown(void)
{
    SDL_DestroyMutex(m.lock);
    free(m.outbox);
    free(m.play);
    free(m.played_until);
    memset(&m, 0, sizeof(m));
}

void Stats_Open(void)
{
    cJSON *const open = event_of("open");
    cJSON_AddStringToObject(open, "screen", "handheld");
    cJSON_AddStringToObject(open, "display", "launcher");
    report_at(open, now_ms());
    cJSON *const input = event_of("input");
    cJSON_AddStringToObject(input, "device", "gamepad");
    report_at(input, now_ms());
}

void Stats_InstallGame(const char *const mod)
{
    cJSON *const event = event_of("install");
    cJSON_AddStringToObject(event, "what", "game");
    cJSON_AddStringToObject(event, "game", mod);
    report_at(event, now_ms());
}

void Stats_InstallLevel(const int level_id)
{
    if (level_id <= 0) {
        return;
    }
    cJSON *const event = event_of("install");
    cJSON_AddStringToObject(event, "what", "trcustoms");
    cJSON_AddNumberToObject(event, "level", level_id);
    report_at(event, now_ms());
}

static bool is_official(const char *const mod)
{
    for (size_t i = 0; i < ARRAY_SIZE(OFFICIAL); i++) {
        if (strcmp(mod, OFFICIAL[i]) == 0) {
            return true;
        }
    }
    return false;
}

void Stats_StartPlay(const char *const mod, const int level_id)
{
    if (m.lock == NULL) {
        return;
    }
    unsigned char bytes[12];
    char session[2 * sizeof(bytes) + 1];
    if (getrandom(bytes, sizeof(bytes), 0) != (ssize_t)sizeof(bytes)) {
        return;
    }
    for (size_t i = 0; i < sizeof(bytes); i++) {
        snprintf(session + 2 * i, 3, "%02x", bytes[i]);
    }
    cJSON *const play = cJSON_CreateObject();
    cJSON_AddStringToObject(play, "session", session);
    const bool official = is_official(mod);
    cJSON_AddStringToObject(play, "game", official ? mod : "custom");
    if (!official && level_id > 0) {
        cJSON_AddNumberToObject(play, "level", level_id);
    }
    cJSON_AddNumberToObject(play, "start", (double)now_ms());
    char *const text = cJSON_PrintUnformatted(play);
    cJSON_Delete(play);
    unlink(m.played_until);
    if (text != NULL) {
        write_file_atomic(m.play, text, strlen(text));
    }
    free(text);
}

void Stats_EndPlay(void)
{
    if (m.lock == NULL) {
        return;
    }
    char *text = NULL;
    size_t size = 0;
    cJSON *const play = read_file(m.play, &text, &size) ? cJSON_Parse(text) : NULL;
    free(text);
    char *until_text = NULL;
    const bool quit = read_file(m.played_until, &until_text, &size);
    const int64_t until = quit ? (int64_t)strtoll(until_text, NULL, 10) * 1000 : 0;
    free(until_text);
    unlink(m.play);
    unlink(m.played_until);

    const cJSON *const session = cJSON_GetObjectItemCaseSensitive(play, "session");
    const cJSON *const game = cJSON_GetObjectItemCaseSensitive(play, "game");
    const cJSON *const level = cJSON_GetObjectItemCaseSensitive(play, "level");
    const cJSON *const start_item = cJSON_GetObjectItemCaseSensitive(play, "start");
    if (!quit || !cJSON_IsString(session) || !cJSON_IsString(game) || !cJSON_IsNumber(start_item)) {
        cJSON_Delete(play);
        return;
    }
    const int64_t start = (int64_t)start_item->valuedouble;
    int total = (int)((until - start) / 60000);
    if (total > 24 * 60) {
        total = 24 * 60;
    }
    if (start < CLOCK_SET_MS || total <= 0 || now_ms() - start > MAX_AGE_MS) {
        cJSON_Delete(play);
        return;
    }
    // The player's local day (0 = Monday) and hour when the game started.
    const time_t start_s = (time_t)(start / 1000);
    struct tm local;
    localtime_r(&start_s, &local);
    const int weekday = (local.tm_wday + 6) % 7;

    // An event a minute's worth at most 60, as the web app sends them as they pass.
    int sent = 0;
    while (sent < total) {
        const int minutes = total - sent < 60 ? total - sent : 60;
        sent += minutes;
        cJSON *const event = event_of("play");
        cJSON_AddStringToObject(event, "session", session->valuestring);
        cJSON_AddStringToObject(event, "game", game->valuestring);
        if (cJSON_IsNumber(level)) {
            cJSON_AddNumberToObject(event, "level", level->valueint);
        }
        cJSON_AddNumberToObject(event, "minutes", minutes);
        cJSON_AddNumberToObject(event, "total", sent);
        cJSON_AddNumberToObject(event, "weekday", weekday);
        cJSON_AddNumberToObject(event, "hour", local.tm_hour);
        report_at(event, start + (int64_t)sent * 60000);
    }
    cJSON_Delete(play);
}

void Stats_Flush(void)
{
    if (m.lock == NULL) {
        return;
    }
    for (;;) {
        SDL_LockMutex(m.lock);
        cJSON *const events = load();
        SDL_UnlockMutex(m.lock);
        const int count = cJSON_GetArraySize(events);
        if (count == 0) {
            cJSON_Delete(events);
            return;
        }
        // The server refuses events older than 30 days whole batches at a
        // time would carry along; they go here.
        const int64_t now = now_ms();
        cJSON *const batch = cJSON_CreateArray();
        int taken = 0;
        const cJSON *event;
        cJSON_ArrayForEach(event, events)
        {
            if (taken == BATCH) {
                break;
            }
            taken++;
            const cJSON *const at = cJSON_GetObjectItemCaseSensitive(event, "at");
            if (cJSON_IsNumber(at) && now - (int64_t)at->valuedouble < MAX_AGE_MS) {
                cJSON_AddItemToArray(batch, cJSON_Duplicate(event, true));
            }
        }
        cJSON_Delete(events);
        cJSON *const body = cJSON_CreateObject();
        cJSON_AddItemToObject(body, "events", batch);
        char *const text = cJSON_PrintUnformatted(body);
        cJSON_Delete(body);
        char *const url = Api_Url("/api/stats/events");
        NET_RESPONSE response;
        const bool answered = text != NULL && Net_Request("POST", url, text, &response);
        const long status = answered ? response.status : 0;
        if (text != NULL) {
            Net_FreeResponse(&response);
        }
        free(url);
        free(text);
        // Too many, or the server is down: later. Anything else it answered
        // is done with, taken or turned down; resending would not help.
        if (!answered || status == 0 || status == 429 || status >= 500) {
            return;
        }
        SDL_LockMutex(m.lock);
        cJSON *const now_kept = load();
        for (int i = 0; i < taken && cJSON_GetArraySize(now_kept) > 0; i++) {
            cJSON_DeleteItemFromArray(now_kept, 0);
        }
        keep(now_kept);
        cJSON_Delete(now_kept);
        SDL_UnlockMutex(m.lock);
    }
}
