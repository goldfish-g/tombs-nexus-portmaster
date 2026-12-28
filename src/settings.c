#include "settings.h"

#include "trx_settings.h"
#include "util.h"

#include <cJSON.h>

#include <SDL.h>

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define STARTING_SETTINGS "starting_settings.json5"
// What the builder had set for their own screen, which no player gets.
#define DEVICE_SETTINGS "device_settings.json5"
#define STARTING_MARK "starting_settings.version"
// The starting settings a profile took last, as the level brought them.
#define STARTING_TAKEN "starting_settings.taken.json5"
// Where the settings in TRX's place go back to: TRX's file, then the profile's.
#define IN_PLAY "settings-in-play"
// The settings every game of an engine shared before each profile had its
// own, for profiles without any to start from.
#define FIRST_SETTINGS "first-settings"

// What TRX itself starts with in the settings a level made for an original
// program can bring. The converter learned them one after the other, so they
// reach levels already played, whose settings file has every setting in it.
static const struct {
    const char *key;
    const char *value;
} TRX_STARTS_WITH[] = {
    { "enable_ps1_rain", "false" },
    { "enable_rain_splashes", "true" },
    { "fog_end", "30" },
    { "fog_start", "22" },
    { "fov", "80" },
    { "gamma", "2.5" },
    { "lighting_contrast", "\"medium\"" },
    { "lighting_curve", "\"saturate\"" },
    { "loading_screens", "\"disabled\"" },
    { "water_color", "\"#72FFFF\"" },
    { "water_color", "\"#80E0FF\"" },
};

// Settings that have to fit the player's screen. Conversions before 1.2 handed
// on the builder's, which fixed the picture at 16:9, say (TRCustoms 3987). A
// level still installed from one of them does not pass them on any more, and
// who has them from it loses them again, unless they changed them.
static const char *const OF_THE_SCREEN[] = { "aspect_mode", "enable_vsync" };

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

static bool is_of_the_screen(const char *const key)
{
    for (size_t i = 0; i < ARRAY_SIZE(OF_THE_SCREEN); i++) {
        if (strcmp(OF_THE_SCREEN[i], key) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_learned(const char *const key)
{
    for (size_t i = 0; i < ARRAY_SIZE(TRX_STARTS_WITH); i++) {
        if (strcmp(TRX_STARTS_WITH[i].key, key) == 0) {
            return true;
        }
    }
    return false;
}

// Whether two values are the same setting: the game writes numbers and
// colours its own way.
static bool is_same(const cJSON *const a, const cJSON *const b)
{
    if (cJSON_IsNumber(a) && cJSON_IsNumber(b)) {
        return fabs(a->valuedouble - b->valuedouble) < 1e-4;
    }
    if (cJSON_IsString(a) && cJSON_IsString(b)) {
        return strcasecmp(a->valuestring, b->valuestring) == 0;
    }
    return cJSON_Compare(a, b, true);
}

static bool is_what_trx_starts_with(const char *const key, const cJSON *const value)
{
    bool same = false;
    for (size_t i = 0; i < ARRAY_SIZE(TRX_STARTS_WITH) && !same; i++) {
        if (strcmp(TRX_STARTS_WITH[i].key, key) == 0) {
            cJSON *const start = cJSON_Parse(TRX_STARTS_WITH[i].value);
            same = is_same(start, value);
            cJSON_Delete(start);
        }
    }
    return same;
}

// The starting settings without those for the builder's screen, and without
// some of those the converter learned, as it writes them: a line each, and no
// comma after the last.
static char *without_settings(const char *const starting_text, const unsigned int without)
{
    char *const out = xmalloc(strlen(starting_text) + 1);
    size_t size = 0;
    unsigned int learned = 0;
    for (const char *line = starting_text; *line != '\0';) {
        const size_t length = strcspn(line, "\n") + (line[strcspn(line, "\n")] == '\n');
        char key[64];
        const bool left_out = sscanf(line, "  \"%63[^\"]\":", key) == 1 && line[2] == '"'
            && (is_of_the_screen(key) || (is_learned(key) && (without >> learned++ & 1) != 0));
        if (!left_out) {
            if (line[0] == '}' && size >= 2 && out[size - 2] == ',') {
                out[size - 2] = '\n';
                size--;
            }
            memcpy(out + size, line, length);
            size += length;
        }
        line += length;
    }
    out[size] = '\0';
    return out;
}

// The starting settings a profile took when only their version was kept: the
// present ones without some of those the converter learned since. NULL when
// they were others.
static cJSON *taken_before(
    const cJSON *const starting, const char *const starting_text, const char *const version)
{
    unsigned int learned = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, starting)
    {
        learned += is_learned(item->string);
    }
    cJSON *result = NULL;
    for (unsigned int without = 1; without < 1u << learned && result == NULL; without++) {
        char *const text = without_settings(starting_text, without);
        char its_version[9];
        version_of(text, its_version);
        if (strcmp(its_version, version) == 0) {
            result = cJSON_Parse(text);
        }
        free(text);
    }
    return result;
}

// Whether TRX could not read what an earlier conversion passed on the way an
// older TRX wrote it, a volume from 0 to 10 or a number for a word, and wrote
// what it usually starts with instead. That is not a choice of the player's.
static bool went_unread(const cJSON *const laid, const cJSON *const usual, const cJSON *const own)
{
    if (usual == NULL || !is_same(usual, own)) {
        return false;
    }
    if (cJSON_IsNumber(laid) && cJSON_IsNumber(usual)) {
        const char *const end = strrchr(laid->string, '_');
        return end != NULL && strcmp(end, "_volume") == 0 && laid->valuedouble > 1.0;
    }
    return cJSON_IsBool(laid) != cJSON_IsBool(usual) || cJSON_IsNumber(laid) != cJSON_IsNumber(usual)
        || cJSON_IsString(laid) != cJSON_IsString(usual);
}

// Whether the player set a profile's setting: it stays when the level brings a
// value for it.
static bool is_players(
    const cJSON *const current, const cJSON *const before, const cJSON *const usual,
    const bool is_first, const cJSON *const item)
{
    const cJSON *const own = cJSON_GetObjectItemCaseSensitive(current, item->string);
    if (own == NULL) {
        return false;
    }
    // Never fewer places to save in than there were: what is in them would be
    // gone from the list.
    if (strcmp(item->string, "maximum_save_slots") == 0 && own->valuedouble > item->valuedouble) {
        return true;
    }
    const cJSON *const last = cJSON_GetObjectItemCaseSensitive(before, item->string);
    const cJSON *const start = cJSON_GetObjectItemCaseSensitive(usual, item->string);
    if (last != NULL) {
        return !is_same(last, own) && !went_unread(last, start, own);
    }
    if (is_learned(item->string)) {
        return !is_what_trx_starts_with(item->string, own);
    }
    // After earlier ones that are not known, it may be the player's.
    if (!is_first && before == NULL) {
        return true;
    }
    return start != NULL && !is_same(start, own);
}

// Settings that say one thing together: where one of them is the player's, all
// of them are.
static const char *const TOGETHER[][6] = {
    { "fog_start", "fog_end" },
    // A level turns up the volume over all others where it turns down the
    // others, so a player who turned any down keeps them all.
    { "master_volume", "sound_volume", "music_volume", "ambient_volume", "cutscene_volume",
      "fmv_volume" },
};

// The settings to leave as they are, by name: those the player set and what
// goes with them.
static cJSON *find_players(
    const cJSON *const current, const cJSON *const before, const cJSON *const usual,
    const bool is_first, const cJSON *const laid)
{
    cJSON *const kept = cJSON_CreateObject();
    const cJSON *item;
    cJSON_ArrayForEach(item, laid)
    {
        if (is_players(current, before, usual, is_first, item)) {
            cJSON_AddTrueToObject(kept, item->string);
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(TOGETHER); i++) {
        bool is_any = false;
        for (size_t j = 0; j < ARRAY_SIZE(TOGETHER[i]) && TOGETHER[i][j] != NULL; j++) {
            is_any = is_any || cJSON_HasObjectItem(kept, TOGETHER[i][j]);
        }
        for (size_t j = 0; is_any && j < ARRAY_SIZE(TOGETHER[i]) && TOGETHER[i][j] != NULL; j++) {
            cJSON_AddTrueToObject(kept, TOGETHER[i][j]);
        }
    }
    return kept;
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

// Takes the settings for the builder's screen from a profile that has them from
// the level: TRX goes back to its own. Which those were is in the settings the
// profile took, or, where they were not kept, in what the level tells of them.
static void give_back_the_screen(
    cJSON *const current, const cJSON *const before, const char *const screen_text)
{
    cJSON *const screen = before == NULL && screen_text != NULL ? cJSON_Parse(screen_text) : NULL;
    for (size_t i = 0; i < ARRAY_SIZE(OF_THE_SCREEN); i++) {
        const cJSON *const builders =
            cJSON_GetObjectItemCaseSensitive(before != NULL ? before : screen, OF_THE_SCREEN[i]);
        const cJSON *const own = cJSON_GetObjectItemCaseSensitive(current, OF_THE_SCREEN[i]);
        if (builders != NULL && own != NULL && is_same(builders, own)) {
            cJSON_DeleteItemFromObjectCaseSensitive(current, OF_THE_SCREEN[i]);
        }
    }
    cJSON_Delete(screen);
}

// The settings with the starting settings laid over them, as text, or NULL to
// leave them as they are: either does not parse. No settings yet start with the
// language alone: TRX picks one itself only while it has no settings file. What
// the player has set themselves stays. The version of the starting settings
// taken last is NULL the first time, their text where only the version was kept.
// The builder's settings for their own screen are NULL where nobody knows them.
// What TRX usually starts with is NULL where the settings are not the player's
// for this game: the level's go over all of them.
static char *lay(
    const char *const current_text, const char *const starting_text, const char *const language,
    const char *const taken_version, const char *const taken_text,
    const char *const screen_text, const char *const usual_text)
{
    cJSON *const laid = cJSON_Parse(starting_text);
    cJSON *const current = current_text != NULL ? cJSON_Parse(current_text) : cJSON_CreateObject();
    if (current_text == NULL && language != NULL) {
        cJSON_AddStringToObject(current, "language", language);
    }
    char *result = NULL;
    if (cJSON_IsObject(laid) && cJSON_IsObject(current)) {
        cJSON *before = NULL;
        if (taken_version != NULL) {
            char version[9] = "";
            if (taken_text != NULL) {
                version_of(taken_text, version);
            }
            before = strcmp(version, taken_version) == 0
                ? cJSON_Parse(taken_text)
                : taken_before(laid, starting_text, taken_version);
            give_back_the_screen(current, before, screen_text);
        }
        cJSON *const usual = usual_text != NULL ? cJSON_Parse(usual_text) : NULL;
        cJSON *const kept = find_players(current, before, usual, taken_version == NULL, laid);
        const cJSON *item;
        cJSON_ArrayForEach(item, laid)
        {
            if (cJSON_HasObjectItem(kept, item->string)) {
                continue;
            }
            cJSON *const copy = cJSON_Duplicate(item, true);
            if (cJSON_GetObjectItemCaseSensitive(current, item->string) != NULL) {
                cJSON_ReplaceItemInObjectCaseSensitive(current, item->string, copy);
            } else {
                cJSON_AddItemToObject(current, item->string, copy);
            }
        }
        cJSON_Delete(kept);
        cJSON_Delete(usual);
        cJSON_Delete(before);
        result = cJSON_Print(current);
    }
    cJSON_Delete(laid);
    cJSON_Delete(current);
    return result;
}

// Lays the game's starting settings over the profile's, once for each version
// of them, so a profile made before the level brought them gets them too.
// Whatever the player has changed stays, also when a newer package of the
// level brings other ones. False when the card refuses; settings that do not
// parse are left as they were.
static bool take_starting_settings(
    const char *const root, const char *const settings_dir, const char *const mod,
    const int engine, const char *const own_path, const bool is_played)
{
    char *const starting_path = xasprintf("%s/games/%s/" STARTING_SETTINGS, root, mod);
    char *const screen_path = xasprintf("%s/games/%s/" DEVICE_SETTINGS, root, mod);
    char *const mark_path = xasprintf("%s/" STARTING_MARK, settings_dir);
    char *const taken_path = xasprintf("%s/" STARTING_TAKEN, settings_dir);
    char *brought = NULL;
    char *starting = NULL;
    char *mark = NULL;
    char *taken = NULL;
    char *own = NULL;
    char *screen = NULL;
    bool ok = true;
    if (read_file(starting_path, &brought, NULL)) {
        char version[9];
        char brought_version[9];
        starting = without_settings(brought, 0);
        version_of(starting, version);
        version_of(brought, brought_version);
        read_file(mark_path, &mark, NULL);
        if (mark != NULL) {
            mark[strcspn(mark, "\r\n")] = '\0';
        }
        if (mark == NULL || strcmp(mark, version) != 0) {
            read_file(own_path, &own, NULL);
            // A profile that kept only the version may still have the level it is of.
            if (mark != NULL && strcmp(mark, brought_version) == 0) {
                taken = xstrdup(brought);
            } else {
                read_file(taken_path, &taken, NULL);
            }
            if (!read_file(screen_path, &screen, NULL)) {
                screen = xstrdup(brought);
            }
            char *const language = own == NULL ? first_language(root, mod, engine) : NULL;
            const char *const usual =
                is_played && engine < (int)ARRAY_SIZE(TRX_SETTINGS) ? TRX_SETTINGS[engine] : NULL;
            char *const laid = lay(own, starting, language, mark, taken, screen, usual);
            free(language);
            if (laid == NULL) {
                log_error("%s: the starting settings or the profile's do not parse; left as they were", mod);
            } else if (
                write_file_atomic(own_path, laid, strlen(laid))
                && write_file_atomic(taken_path, starting, strlen(starting))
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
    free(taken);
    free(mark);
    free(starting);
    free(screen);
    free(brought);
    free(taken_path);
    free(mark_path);
    free(screen_path);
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
    const bool is_played = file_exists(own_path);

    bool ok = start_from_first_settings(data_dir, engine, trx_path, own_path, file_exists(in_play_path))
        && take_starting_settings(root, settings_dir, mod, engine, own_path, is_played);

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
