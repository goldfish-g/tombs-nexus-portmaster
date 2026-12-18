#include "levels.h"

#include "install.h"
#include "net.h"
#include "util.h"

#include <cJSON.h>
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

static const char *const SORT_KEYS[SORT_COUNT] = { "newest", "rating", "downloads", "name" };
static const char *const SORT_NAMES[SORT_COUNT] = { "Newest", "Best rated", "Most downloaded", "A to Z" };

const char *Levels_SortName(const LEVEL_SORT sort)
{
    return sort >= 0 && sort < SORT_COUNT ? SORT_NAMES[sort] : "";
}

static const char *str(const cJSON *const object, const char *const key)
{
    const cJSON *const item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

static char *dup_or_null(const char *const text)
{
    return text ? xstrdup(text) : NULL;
}

static double num(const cJSON *const object, const char *const key)
{
    const cJSON *const item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(item) ? item->valuedouble : 0;
}

// Joins an array of strings with ", ".
static char *joined(const cJSON *const array)
{
    char *out = xstrdup("");
    const cJSON *item;
    cJSON_ArrayForEach(item, array)
    {
        if (!cJSON_IsString(item)) {
            continue;
        }
        char *const next = xasprintf("%s%s%s", out, out[0] ? ", " : "", item->valuestring);
        free(out);
        out = next;
    }
    return out;
}

static bool from_object(const cJSON *const object, LEVEL *const level)
{
    memset(level, 0, sizeof(*level));
    if (!cJSON_IsObject(object) || str(object, "name") == NULL) {
        return false;
    }
    level->id = (int)num(object, "id");
    level->name = xstrdup(str(object, "name"));
    level->game = (int)num(object, "game");
    level->authors = joined(cJSON_GetObjectItemCaseSensitive(object, "authors"));
    level->difficulty = dup_or_null(str(object, "difficulty"));
    level->duration = dup_or_null(str(object, "duration"));
    level->rating = dup_or_null(str(cJSON_GetObjectItemCaseSensitive(object, "rating"), "name"));
    level->cover = dup_or_null(str(object, "cover"));
    level->release = dup_or_null(str(object, "releaseDate"));
    level->downloads = (int)num(object, "downloads");
    level->size = (int64_t)num(cJSON_GetObjectItemCaseSensitive(object, "file"), "sizeBytes");
    level->unplayable = dup_or_null(str(object, "unplayable"));
    level->json = cJSON_PrintUnformatted(object);
    return true;
}

bool Levels_FromJson(const char *const json, LEVEL *const level)
{
    cJSON *const object = cJSON_Parse(json ? json : "");
    const bool ok = from_object(object, level);
    cJSON_Delete(object);
    return ok;
}

void Levels_Free(LEVEL *const level)
{
    free(level->name);
    free(level->authors);
    free(level->difficulty);
    free(level->duration);
    free(level->rating);
    free(level->cover);
    free(level->release);
    free(level->unplayable);
    free(level->json);
    memset(level, 0, sizeof(*level));
}

LEVEL Levels_Copy(const LEVEL *const level)
{
    LEVEL copy;
    if (level->json == NULL || !Levels_FromJson(level->json, &copy)) {
        memset(&copy, 0, sizeof(copy));
        copy.id = level->id;
        copy.name = dup_or_null(level->name);
    }
    return copy;
}

void Levels_FreeList(LEVEL_LIST *const list)
{
    for (int i = 0; i < list->count; i++) {
        Levels_Free(&list->items[i]);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

// Percent-encodes text for a query string.
static char *url_encode(const char *const text)
{
    char *const out = xmalloc(strlen(text) * 3 + 1);
    char *o = out;
    for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
        if (isalnum(*c) || *c == '-' || *c == '_' || *c == '.' || *c == '~') {
            *o++ = (char)*c;
        } else {
            o += sprintf(o, "%%%02X", *c);
        }
    }
    *o = '\0';
    return out;
}

bool Levels_FetchPage(
    const int game, const int page, const LEVEL_SORT sort, const char *const search,
    LEVEL_LIST *const list, API_ERROR *const error)
{
    char *const query = url_encode(search ? search : "");
    char *const path = xasprintf("/api/trcustoms/levels?game=%d&page=%d&sort=%s%s%s", game, page,
                                 SORT_KEYS[sort], query[0] ? "&search=" : "", query);
    free(query);
    cJSON *const json = Api_Json("GET", path, NULL, error);
    free(path);
    if (json == NULL) {
        return false;
    }
    const cJSON *const levels = cJSON_GetObjectItemCaseSensitive(json, "levels");
    const int more = cJSON_GetArraySize(levels);
    list->items = xrealloc(list->items, sizeof(LEVEL) * (size_t)(list->count + more + 1));
    const cJSON *item;
    cJSON_ArrayForEach(item, levels)
    {
        if (from_object(item, &list->items[list->count])) {
            list->count++;
        }
    }
    list->page = (int)num(json, "page");
    list->pages = (int)num(json, "pages");
    list->total = (int)num(json, "total");
    cJSON_Delete(json);
    return true;
}

// ------------------------------------------------------------- details

// TRCustoms' markup as plain text: Markdown, [center] and [o] style tags.
static char *plain_text(const char *const markup)
{
    const size_t length = strlen(markup);
    char *const out = xmalloc(length + 1);
    size_t o = 0;
    for (size_t i = 0; i < length;) {
        const char c = markup[i];
        if (c == '[') {
            // [tag] or [/tag]: dropped. [text](link): the text.
            const char *const close = strchr(markup + i, ']');
            if (close != NULL && close[1] == '(') {
                const char *const end = strchr(close, ')');
                if (end != NULL) {
                    memcpy(out + o, markup + i + 1, (size_t)(close - markup - i - 1));
                    o += (size_t)(close - markup - i - 1);
                    i = (size_t)(end - markup) + 1;
                    continue;
                }
            }
            if (close != NULL && close - (markup + i) <= 12 && strchr(markup + i + 1, '[') != markup + i + 1) {
                bool tag = true;
                for (const char *t = markup + i + 1; t < close; t++) {
                    if (!(isalnum((unsigned char)*t) || *t == '/' || *t == '=' || *t == '#')) {
                        tag = false;
                    }
                }
                if (tag) {
                    i = (size_t)(close - markup) + 1;
                    continue;
                }
            }
        }
        if (c == '*' || c == '_' || c == '`') {
            i++;
            continue;
        }
        if ((i == 0 || markup[i - 1] == '\n') && c == '#') {
            while (markup[i] == '#' || markup[i] == ' ') {
                i++;
            }
            continue;
        }
        if ((i == 0 || markup[i - 1] == '\n') && strncmp(markup + i, "---", 3) == 0) {
            while (markup[i] == '-') {
                i++;
            }
            continue;
        }
        if (c == '\r') {
            i++;
            continue;
        }
        out[o++] = c;
        i++;
    }
    out[o] = '\0';
    // No more than one blank line in a row.
    size_t w = 0;
    int newlines = 0;
    for (size_t r = 0; out[r]; r++) {
        newlines = out[r] == '\n' ? newlines + 1 : 0;
        if (newlines <= 2) {
            out[w++] = out[r];
        }
    }
    out[w] = '\0';
    while (w > 0 && (out[w - 1] == '\n' || out[w - 1] == ' ')) {
        out[--w] = '\0';
    }
    char *start = out;
    while (*start == '\n') {
        start++;
    }
    char *const result = xstrdup(start);
    free(out);
    return result;
}

bool Levels_FetchDetails(const int id, LEVEL_DETAILS *const details, API_ERROR *const error)
{
    memset(details, 0, sizeof(*details));
    char *const path = xasprintf("/api/trcustoms/levels/%d", id);
    cJSON *const json = Api_Json("GET", path, NULL, error);
    free(path);
    if (json == NULL) {
        return false;
    }
    details->description = plain_text(str(json, "description") ? str(json, "description") : "");
    details->tags = joined(cJSON_GetObjectItemCaseSensitive(json, "tags"));
    const cJSON *const shots = cJSON_GetObjectItemCaseSensitive(json, "screenshots");
    details->screenshots = xcalloc((size_t)cJSON_GetArraySize(shots) + 1, sizeof(char *));
    const cJSON *item;
    cJSON_ArrayForEach(item, shots)
    {
        if (cJSON_IsString(item)) {
            details->screenshots[details->screenshot_count++] = xstrdup(item->valuestring);
        }
    }
    cJSON_Delete(json);
    return true;
}

void Levels_FreeDetails(LEVEL_DETAILS *const details)
{
    free(details->description);
    free(details->tags);
    for (int i = 0; i < details->screenshot_count; i++) {
        free(details->screenshots[i]);
    }
    free(details->screenshots);
    memset(details, 0, sizeof(*details));
}

// ------------------------------------------------------------- package

bool Levels_RequestPackage(
    const int id, const char *const mod, const char *const title, PACKAGE_STATUS *const status,
    API_ERROR *const error)
{
    memset(status, 0, sizeof(*status));
    cJSON *const body = cJSON_CreateObject();
    if (mod != NULL) {
        cJSON_AddStringToObject(body, "mod", mod);
    }
    if (title != NULL) {
        cJSON_AddStringToObject(body, "title", title);
    }
    char *const text = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    char *const path = xasprintf("/api/trcustoms/levels/%d/package", id);
    cJSON *const json = Api_Json("POST", path, text, error);
    free(path);
    free(text);
    if (json == NULL) {
        return false;
    }
    const char *const state = str(json, "status");
    snprintf(status->mod, sizeof(status->mod), "%s", str(json, "mod") ? str(json, "mod") : "");
    if (state != NULL && strcmp(state, "ready") == 0) {
        status->state = PACKAGE_READY;
        snprintf(status->url, sizeof(status->url), "%s", str(json, "url") ? str(json, "url") : "");
        status->size = (int64_t)num(json, "sizeBytes");
        status->engine = (int)num(json, "engine");
        status->file_id = (int)num(json, "fileId");
        status->version = (int)num(json, "version");
    } else if (state != NULL && strcmp(state, "queued") == 0) {
        status->state = PACKAGE_QUEUED;
        status->position = (int)num(json, "position");
    } else if (state != NULL && strcmp(state, "converting") == 0) {
        status->state = PACKAGE_CONVERTING;
    } else if (state != NULL && strcmp(state, "unplayable") == 0) {
        status->state = PACKAGE_UNPLAYABLE;
        snprintf(status->message, sizeof(status->message), "%s", str(json, "reason") ? str(json, "reason") : "TRX cannot play this level.");
    } else {
        status->state = PACKAGE_FAILED;
        snprintf(status->message, sizeof(status->message), "%s", str(json, "message") ? str(json, "message") : "The level could not be converted.");
    }
    cJSON_Delete(json);
    // A package is files under the level's own directory.
    if (status->state == PACKAGE_READY
        && (strncmp(status->mod, "custom-", 7) != 0 || strchr(status->mod, '/') || strstr(status->mod, "..")
            || strncmp(status->url, "/api/", 5) != 0)) {
        status->state = PACKAGE_FAILED;
        snprintf(status->message, sizeof(status->message), "The server sent a package this launcher cannot use.");
    }
    return true;
}

// ------------------------------------------------------------- pictures

bool Levels_FetchPicture(const char *const path, const int max_w, const int max_h, PICTURE *const picture)
{
    memset(picture, 0, sizeof(*picture));
    if (path == NULL || strncmp(path, "/api/", 5) != 0) {
        return false;
    }
    char *const url = Api_Url(path);
    NET_RESPONSE response;
    Net_Send("GET", url, NULL, NULL, 0, &response);
    free(url);
    bool ok = false;
    if (response.status == 200 && response.body_size > 0 && response.body_size < 32 * 1024 * 1024) {
        int w, h, channels;
        uint8_t *const pixels = stbi_load_from_memory(
            (const stbi_uc *)response.body, (int)response.body_size, &w, &h, &channels, 4);
        if (pixels != NULL && w > 0 && h > 0) {
            // Box filter down to fit: what the screen shows, not more.
            int step = 1;
            while (w / step > max_w || h / step > max_h) {
                step++;
            }
            const int out_w = w / step;
            const int out_h = h / step;
            picture->rgba = xmalloc((size_t)out_w * (size_t)out_h * 4);
            for (int y = 0; y < out_h; y++) {
                for (int x = 0; x < out_w; x++) {
                    unsigned sum[4] = { 0 };
                    for (int dy = 0; dy < step; dy++) {
                        const uint8_t *const row = pixels + ((size_t)(y * step + dy) * (size_t)w + (size_t)x * (size_t)step) * 4;
                        for (int dx = 0; dx < step; dx++) {
                            for (int c = 0; c < 4; c++) {
                                sum[c] += row[dx * 4 + c];
                            }
                        }
                    }
                    uint8_t *const out = picture->rgba + ((size_t)y * (size_t)out_w + (size_t)x) * 4;
                    for (int c = 0; c < 4; c++) {
                        out[c] = (uint8_t)(sum[c] / (unsigned)(step * step));
                    }
                }
            }
            picture->width = out_w;
            picture->height = out_h;
            ok = true;
        }
        stbi_image_free(pixels);
    }
    Net_FreeResponse(&response);
    return ok;
}

void Levels_FreePicture(PICTURE *const picture)
{
    free(picture->rgba);
    memset(picture, 0, sizeof(*picture));
}

// ------------------------------------------------------------ installed

static bool valid_custom_mod(const char *const mod)
{
    if (mod == NULL || strncmp(mod, "custom-", 7) != 0 || strlen(mod) > 80) {
        return false;
    }
    for (const char *c = mod; *c; c++) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '_' || *c == '.')) {
            return false;
        }
    }
    return strstr(mod, "..") == NULL;
}

static char *level_file(const char *const data_dir, const char *const mod)
{
    return xasprintf("%s/levels/%s.json", data_dir, mod);
}

static cJSON *read_json_file(const char *const path)
{
    char *text;
    if (!read_file(path, &text, NULL)) {
        return NULL;
    }
    cJSON *const json = cJSON_Parse(text);
    free(text);
    return json;
}

bool Levels_SaveInstalled(
    const char *const data_dir, const PACKAGE_STATUS *const package, const char *const name,
    const int level_id, const char *const summary_json)
{
    if (!valid_custom_mod(package->mod)) {
        return false;
    }
    cJSON *const record = cJSON_CreateObject();
    cJSON_AddStringToObject(record, "mod", package->mod);
    cJSON_AddStringToObject(record, "name", name);
    cJSON_AddNumberToObject(record, "engine", package->engine);
    cJSON_AddNumberToObject(record, "levelId", level_id);
    cJSON_AddNumberToObject(record, "fileId", package->file_id);
    cJSON_AddNumberToObject(record, "version", package->version);
    cJSON_AddNumberToObject(record, "sizeBytes", (double)package->size);
    cJSON *const summary = summary_json ? cJSON_Parse(summary_json) : NULL;
    if (summary != NULL) {
        cJSON_AddItemToObject(record, "summary", summary);
    }
    char *const text = cJSON_Print(record);
    cJSON_Delete(record);
    char *const path = level_file(data_dir, package->mod);
    const bool ok = make_parent_dirs(path) && write_file_atomic(path, text, strlen(text));
    free(path);
    free(text);
    return ok;
}

// Whether a cloud level's source is TRCustoms, the only kind this launcher can fetch.
static bool same_kind(const cJSON *const source)
{
    const char *const kind = str(source, "kind");
    return kind != NULL && strcmp(kind, "trcustoms") == 0;
}

static void add_mine(MY_LEVELS *const levels, const cJSON *const record, const bool installed)
{
    const char *const mod = str(record, "mod");
    const char *const name = str(record, "name");
    if (!valid_custom_mod(mod) || name == NULL) {
        return;
    }
    for (int i = 0; i < levels->count; i++) {
        if (strcmp(levels->items[i].mod, mod) == 0) {
            return;
        }
    }
    levels->items = xrealloc(levels->items, sizeof(MY_LEVEL) * (size_t)(levels->count + 1));
    MY_LEVEL *const level = &levels->items[levels->count++];
    memset(level, 0, sizeof(*level));
    level->mod = xstrdup(mod);
    level->name = xstrdup(name);
    level->engine = (int)num(record, "engine");
    level->installed = installed;
    const cJSON *const summary = cJSON_GetObjectItemCaseSensitive(record, "summary");
    if (!from_object(summary, &level->summary)) {
        memset(&level->summary, 0, sizeof(level->summary));
    }
    level->level_id = (int)num(record, "levelId");
    const cJSON *const source = cJSON_GetObjectItemCaseSensitive(record, "source");
    if (level->level_id == 0 && same_kind(source)) {
        level->level_id = (int)num(source, "levelId");
    }
}

static int compare_mine(const void *const a, const void *const b)
{
    const MY_LEVEL *const x = a;
    const MY_LEVEL *const y = b;
    if (x->installed != y->installed) {
        return x->installed ? -1 : 1;
    }
    return strcasecmp(x->name, y->name);
}

MY_LEVELS Levels_ListMine(const char *const data_dir)
{
    MY_LEVELS levels = { 0 };
    char *const dir_path = xasprintf("%s/levels", data_dir);
    DIR *const dir = opendir(dir_path);
    free(dir_path);
    if (dir != NULL) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            const size_t length = strlen(entry->d_name);
            if (length < 6 || strcmp(entry->d_name + length - 5, ".json") != 0) {
                continue;
            }
            char *const path = xasprintf("%s/levels/%s", data_dir, entry->d_name);
            cJSON *const record = read_json_file(path);
            free(path);
            const char *const mod = str(record, "mod");
            if (mod != NULL && Install_IsInstalled(data_dir, mod)) {
                add_mine(&levels, record, true);
            }
            cJSON_Delete(record);
        }
        closedir(dir);
    }
    // The cloud's, added on other devices, from the last sync.
    char *const cloud_path = xasprintf("%s/cloud-levels.json", data_dir);
    cJSON *const cloud = read_json_file(cloud_path);
    free(cloud_path);
    const cJSON *level;
    cJSON_ArrayForEach(level, cloud)
    {
        const cJSON *const source = cJSON_GetObjectItemCaseSensitive(level, "source");
        if (same_kind(source) && str(level, "layout") && strcmp(str(level, "layout"), "custom") == 0) {
            add_mine(&levels, level, false);
        }
    }
    cJSON_Delete(cloud);
    qsort(levels.items, (size_t)levels.count, sizeof(MY_LEVEL), compare_mine);
    return levels;
}

void Levels_FreeMine(MY_LEVELS *const levels)
{
    for (int i = 0; i < levels->count; i++) {
        free(levels->items[i].mod);
        free(levels->items[i].name);
        Levels_Free(&levels->items[i].summary);
    }
    free(levels->items);
    memset(levels, 0, sizeof(*levels));
}

bool Levels_PutCloud(const char *const data_dir, const char *const mod, const bool restore)
{
    if (!valid_custom_mod(mod)) {
        return false;
    }
    char *const path = level_file(data_dir, mod);
    cJSON *const record = read_json_file(path);
    free(path);
    if (record == NULL) {
        return false;
    }
    cJSON *const body = cJSON_CreateObject();
    cJSON_AddStringToObject(body, "mod", mod);
    cJSON_AddStringToObject(body, "name", str(record, "name") ? str(record, "name") : mod);
    cJSON_AddNumberToObject(body, "engine", num(record, "engine"));
    cJSON_AddStringToObject(body, "layout", "custom");
    cJSON *const source = cJSON_AddObjectToObject(body, "source");
    cJSON_AddStringToObject(source, "kind", "trcustoms");
    cJSON_AddNumberToObject(source, "levelId", num(record, "levelId"));
    cJSON_AddNumberToObject(source, "fileId", num(record, "fileId"));
    cJSON_AddNumberToObject(source, "version", num(record, "version"));
    const cJSON *const summary = cJSON_GetObjectItemCaseSensitive(record, "summary");
    if (cJSON_IsObject(summary)) {
        // The fields the cloud keeps; the details' text stays out.
        static const char *const keys[] = {
            "id", "name", "game", "engineName", "authors", "difficulty", "duration", "rating",
            "genres", "cover", "releaseDate", "downloads", "reviews", "file",
        };
        cJSON *const kept = cJSON_AddObjectToObject(body, "summary");
        for (size_t i = 0; i < ARRAY_SIZE(keys); i++) {
            const cJSON *const item = cJSON_GetObjectItemCaseSensitive(summary, keys[i]);
            if (item != NULL) {
                cJSON_AddItemToObject(kept, keys[i], cJSON_Duplicate(item, true));
            }
        }
        const cJSON *const file = cJSON_GetObjectItemCaseSensitive(summary, "file");
        if (num(file, "sizeBytes") > 0 && num(file, "id") == num(record, "fileId")) {
            cJSON_AddNumberToObject(source, "sizeBytes", num(file, "sizeBytes"));
        }
    }
    if (restore) {
        cJSON_AddTrueToObject(body, "restore");
    }
    cJSON_Delete(record);
    char *const text = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    char *const api = xasprintf("/api/cloud/levels/%s", mod);
    API_ERROR error = { { 0 } };
    cJSON *const answer = Api_Json("PUT", api, text, &error);
    free(api);
    free(text);
    const bool ok = answer != NULL;
    if (!ok) {
        log_error("Listing %s in the cloud: %s", mod, error.message);
    }
    cJSON_Delete(answer);
    return ok;
}

GAME Levels_AsGame(const MY_LEVEL *const level)
{
    return (GAME) {
        .id = xstrdup(level->mod),
        .mod = xstrdup(level->mod),
        .name = xstrdup(level->name),
        .url = xstrdup(""),
        .engine = level->engine,
        .free = true,
        .unlocked = true,
    };
}
