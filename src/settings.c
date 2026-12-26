#include "settings.h"

#include "util.h"

#include <cJSON.h>

#include <SDL.h>

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define STARTING_SETTINGS "starting_settings.json5"
#define STARTING_MARK "starting_settings.version"
// Where the settings in TRX's place go back to: TRX's file, then the profile's.
#define IN_PLAY "settings-in-play"
// The settings every game of an engine shared before each profile had its
// own, for profiles without any to start from.
#define FIRST_SETTINGS "first-settings"

// A short, stable name for a version of a game's starting settings.
static void version_of(const char *const text, char out[9])
{
    uint32_t hash = 0x811c9dc5u;
    for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
        hash ^= *c;
        hash *= 0x01000193u;
    }
    snprintf(out, 9, "%08x", hash);
}

// The languages a game's strings come in, by the names of their files:
// strings-de.json5 is German, strings.json5 English.
typedef struct {
    char **codes;
    int count;
} LANGUAGES;

static void find_languages(LANGUAGES *const found, char *const dir_path, const char *const name)
{
    DIR *const dir = opendir(dir_path);
    free(dir_path);
    if (dir == NULL) {
        return;
    }
    const struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *const code = entry->d_name + strlen(name);
        const char *const end = strrchr(entry->d_name, '.');
        if (strncmp(entry->d_name, name, strlen(name)) != 0 || end == NULL
            || strcmp(end, ".json5") != 0 || (code != end && *code != '-')) {
            continue;
        }
        found->codes = xrealloc(found->codes, (found->count + 1) * sizeof(char *));
        found->codes[found->count++] =
            code == end ? xstrdup("en") : xasprintf("%.*s", (int)(end - code - 1), code + 1);
    }
    closedir(dir);
}

// The language TRX would pick on its first run, by the same rules
// (lang_match.c): the first of the system's languages the game has exactly,
// else one it has without a region, else one of another region of it. NULL
// when it has none of them.
static char *first_language(const char *const root, const char *const mod, const int engine)
{
    LANGUAGES found = { 0 };
    find_languages(&found, xasprintf("%s/cfg", root), "base_strings");
    find_languages(&found, xasprintf("%s/games/tr%d", root, engine), "strings");
    find_languages(&found, xasprintf("%s/games/%s", root, mod), "strings");

    char *match = NULL;
    SDL_Locale *const wanted = SDL_GetPreferredLocales();
    enum { EXACT, NO_REGION, OTHER_REGION, PASSES };
    for (int pass = EXACT; wanted != NULL && match == NULL && pass < PASSES; pass++) {
        for (const SDL_Locale *want = wanted; match == NULL && want->language != NULL; want++) {
            const size_t length = strlen(want->language);
            for (int i = 0; match == NULL && i < found.count; i++) {
                const char *const code = found.codes[i];
                if (strncasecmp(code, want->language, length) != 0
                    || (code[length] != '\0' && code[length] != '-')) {
                    continue;
                }
                const char *const region = code[length] == '-' ? code + length + 1 : NULL;
                if (pass == OTHER_REGION || (pass == NO_REGION && region == NULL)
                    || (pass == EXACT
                        && (region == NULL ? want->country == NULL
                                           : want->country != NULL
                                    && strcasecmp(region, want->country) == 0))) {
                    match = xstrdup(code);
                }
            }
        }
    }
    SDL_free(wanted);
    for (int i = 0; i < found.count; i++) {
        free(found.codes[i]);
    }
    free(found.codes);
    return match;
}

// The settings with the starting settings laid over them, as text, or NULL to
// leave them as they are: either does not parse. No settings yet start with the
// language alone: TRX picks one itself only while it has no settings file.
static char *lay(
    const char *const current_text, const char *const starting_text, const char *const language)
{
    cJSON *const laid = cJSON_Parse(starting_text);
    cJSON *const current = current_text != NULL ? cJSON_Parse(current_text) : cJSON_CreateObject();
    if (current_text == NULL && language != NULL) {
        cJSON_AddStringToObject(current, "language", language);
    }
    char *result = NULL;
    if (cJSON_IsObject(laid) && cJSON_IsObject(current)) {
        const cJSON *item;
        cJSON_ArrayForEach(item, laid)
        {
            cJSON *const copy = cJSON_Duplicate(item, true);
            if (cJSON_HasObjectItem(current, item->string)) {
                cJSON_ReplaceItemInObjectCaseSensitive(current, item->string, copy);
            } else {
                cJSON_AddItemToObject(current, item->string, copy);
            }
        }
        result = cJSON_Print(current);
    }
    cJSON_Delete(laid);
    cJSON_Delete(current);
    return result;
}

// Lays the game's starting settings over the profile's, once for each version
// of them, so a profile made before the level brought them gets them too, and
// whatever the player changes afterwards stays. False when the card refuses;
// settings that do not parse are left as they were.
static bool take_starting_settings(
    const char *const root, const char *const settings_dir, const char *const mod,
    const int engine, const char *const own_path)
{
    char *const starting_path = xasprintf("%s/games/%s/" STARTING_SETTINGS, root, mod);
    char *const mark_path = xasprintf("%s/" STARTING_MARK, settings_dir);
    char *starting = NULL;
    char *mark = NULL;
    char *own = NULL;
    bool ok = true;
    if (read_file(starting_path, &starting, NULL)) {
        char version[9];
        version_of(starting, version);
        read_file(mark_path, &mark, NULL);
        if (mark != NULL) {
            mark[strcspn(mark, "\r\n")] = '\0';
        }
        if (mark == NULL || strcmp(mark, version) != 0) {
            read_file(own_path, &own, NULL);
            char *const language = own == NULL ? first_language(root, mod, engine) : NULL;
            char *const laid = lay(own, starting, language);
            free(language);
            if (laid == NULL) {
                log_error("%s: the starting settings or the profile's do not parse; left as they were", mod);
            } else if (
                write_file_atomic(own_path, laid, strlen(laid))
                && write_file_atomic(mark_path, version, strlen(version))) {
                log_info("%s: laid its starting settings (%s) over the profile's", mod, version);
            } else {
                log_error("%s: could not keep its starting settings in %s", mod, settings_dir);
                ok = false;
            }
            free(laid);
        }
    }
    free(own);
    free(mark);
    free(starting);
    free(mark_path);
    free(starting_path);
    return ok;
}

// Gives a profile without settings the ones the player had before profiles
// kept them. TRX's file is theirs when no profile's is in its place: it is
// put aside the first time, before a profile's own takes the place.
static bool start_from_first_settings(
    const char *const data_dir, const int engine, const char *const trx_path,
    const char *const own_path, const bool in_play)
{
    char *const first_path = xasprintf("%s/" FIRST_SETTINGS "/TR%dX.json5", data_dir, engine);
    bool ok = true;
    if (!in_play && file_exists(trx_path) && !file_exists(first_path)) {
        ok = make_parent_dirs(first_path) && rename(trx_path, first_path) == 0;
    }
    if (ok && !file_exists(own_path) && file_exists(first_path)) {
        ok = make_parent_dirs(own_path) && copy_file(first_path, own_path);
    }
    free(first_path);
    return ok;
}

bool Settings_HandOver(
    const char *const data_dir, const char *const root, const char *const settings_dir,
    const char *const mod, const int engine)
{
    if (engine < 1 || engine > 9) {
        // TRX names the file; the game plays with what is there.
        log_error("%s: no engine to name its settings file after (%d)", mod, engine);
        return true;
    }
    char *const trx_path = xasprintf("%s/cfg/TR%dX.json5", root, engine);
    char *const own_path = xasprintf("%s/TR%dX.json5", settings_dir, engine);
    char *const in_play_path = xasprintf("%s/" IN_PLAY, data_dir);

    bool ok = start_from_first_settings(data_dir, engine, trx_path, own_path, file_exists(in_play_path))
        && take_starting_settings(root, settings_dir, mod, engine, own_path);

    // The profile's settings, or none for TRX to start from its defaults:
    // never those of the game played before.
    if (ok) {
        // The note first, so that the file is never taken for the player's.
        char *const note = xasprintf("%s\n%s\n", trx_path, own_path);
        ok = (unlink(trx_path) == 0 || errno == ENOENT)
            && write_file_atomic(in_play_path, note, strlen(note))
            && (!file_exists(own_path) || copy_file(own_path, trx_path));
        free(note);
    }
    if (!ok) {
        log_error("%s: could not hand its settings over to TRX", mod);
    }
    free(in_play_path);
    free(own_path);
    free(trx_path);
    return ok;
}

void Settings_TakeBack(const char *const data_dir)
{
    char *const in_play_path = xasprintf("%s/" IN_PLAY, data_dir);
    char *note = NULL;
    bool done = true;
    if (read_file(in_play_path, &note, NULL)) {
        char *const trx_path = strtok(note, "\n");
        char *const own_path = trx_path != NULL ? strtok(NULL, "\n") : NULL;
        if (own_path != NULL && file_exists(trx_path)) {
            if (copy_file(trx_path, own_path)) {
                // Out of TRX's place: what is found there is nobody's.
                unlink(trx_path);
                log_info("kept the settings TRX played with in %s", own_path);
            } else {
                // Tried again at the next start.
                log_error("could not keep the settings TRX played with in %s", own_path);
                done = false;
            }
        }
        if (done) {
            unlink(in_play_path);
        }
    }
    free(note);
    free(in_play_path);
}
