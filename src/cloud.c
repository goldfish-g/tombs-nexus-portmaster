#include "cloud.h"

#include "levels.h"
#include "net.h"
#include "util.h"

#include <cJSON.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <mbedtls/sha256.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// The cloud's limits on paths (shared/cloud.ts CLOUD_SAVE_PATH): a file in
// saves/, at most four directories deep, names of up to 120 characters.
#define MAX_SAVE_DEPTH 4
#define MAX_NAME 120

// ------------------------------------------------------------- helpers

static char *now_iso(void)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    struct tm tm;
    gmtime_r(&now.tv_sec, &tm);
    return xasprintf(
        "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ", tm.tm_year + 1900, tm.tm_mon + 1,
        tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, now.tv_nsec / 1000000);
}

static char *new_uuid(void)
{
    uint8_t b[16];
    if (getrandom(b, sizeof(b), 0) != (ssize_t)sizeof(b)) {
        return NULL;
    }
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    return xasprintf(
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11],
        b[12], b[13], b[14], b[15]);
}

static void sha256_hex(const void *const data, const size_t size, char out[65])
{
    unsigned char digest[32];
    mbedtls_sha256(data, size, digest, 0);
    for (int i = 0; i < 32; i++) {
        snprintf(out + i * 2, 3, "%02x", digest[i]);
    }
}

static const char *str(const cJSON *const object, const char *const key)
{
    const cJSON *const item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

static double num(const cJSON *const object, const char *const key)
{
    const cJSON *const item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(item) ? item->valuedouble : 0;
}

static void set(cJSON *const object, const char *const key, cJSON *const value)
{
    if (cJSON_GetObjectItemCaseSensitive(object, key) != NULL) {
        cJSON_ReplaceItemInObjectCaseSensitive(object, key, value);
    } else {
        cJSON_AddItemToObject(object, key, value);
    }
}

static void set_str(cJSON *const object, const char *const key, const char *const value)
{
    set(object, key, value ? cJSON_CreateString(value) : cJSON_CreateNull());
}

// Whether ISO time a is later than b; a missing time is never later.
static bool later(const char *const a, const char *const b)
{
    return a != NULL && (b == NULL || strcmp(a, b) > 0);
}

static cJSON *read_json(const char *const path)
{
    char *text;
    if (!read_file(path, &text, NULL)) {
        return NULL;
    }
    cJSON *const json = cJSON_Parse(text);
    free(text);
    return json;
}

static bool write_json(const char *const path, const cJSON *const json)
{
    char *const text = cJSON_Print(json);
    const bool ok = text != NULL && make_parent_dirs(path)
        && write_file_atomic(path, text, strlen(text));
    free(text);
    return ok;
}

// A profile id is a single safe path segment (shared/cloud.ts CLOUD_PROFILE_ID).
static bool valid_id(const char *const id)
{
    const size_t length = id ? strlen(id) : 0;
    if (length < 8 || length > 64) {
        return false;
    }
    for (const char *c = id; *c; c++) {
        if (!(*c == '-' || (*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z')
              || (*c >= 'A' && *c <= 'Z'))) {
            return false;
        }
    }
    return true;
}

// A mod is a single safe path segment (shared/cloud.ts CLOUD_MOD).
static bool valid_mod(const char *const mod)
{
    const size_t length = mod ? strlen(mod) : 0;
    if (length < 1 || length > 80 || mod[0] == '.' || mod[0] == '_' || mod[0] == '-') {
        return false;
    }
    for (const char *c = mod; *c; c++) {
        if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || *c == '.'
              || *c == '_' || *c == '-')) {
            return false;
        }
    }
    return strstr(mod, "..") == NULL;
}

// A save file's path as the cloud names it: saves/ and up to four more parts.
static bool valid_save_path(const char *const path)
{
    if (strncmp(path, "saves/", 6) != 0 || !is_safe_relative_path(path)) {
        return false;
    }
    int parts = 0;
    for (const char *part = path + 6; *part;) {
        const size_t length = strcspn(part, "/");
        if (length == 0 || length > MAX_NAME || ++parts > MAX_SAVE_DEPTH) {
            return false;
        }
        part += length;
        if (*part == '/') {
            part++;
        }
    }
    return parts > 0;
}

// ------------------------------------------------------------ profiles

static char *profile_dir(const char *const data_dir, const char *const id)
{
    return xasprintf("%s/profiles/%s", data_dir, id);
}

static char *profile_file(const char *const data_dir, const char *const id)
{
    return xasprintf("%s/profiles/%s/profile.json", data_dir, id);
}

static cJSON *load_profile(const char *const data_dir, const char *const id)
{
    char *const path = profile_file(data_dir, id);
    cJSON *const profile = read_json(path);
    free(path);
    if (profile != NULL
        && (!cJSON_IsObject(profile) || str(profile, "title") == NULL
            || str(profile, "mod") == NULL || str(profile, "name") == NULL)) {
        cJSON_Delete(profile);
        return NULL;
    }
    return profile;
}

static bool save_profile(const char *const data_dir, const cJSON *const profile)
{
    const char *const id = str(profile, "id");
    if (!valid_id(id)) {
        return false;
    }
    char *const path = profile_file(data_dir, id);
    const bool ok = write_json(path, profile);
    free(path);
    return ok;
}

// Every profile on the card.
static cJSON *load_profiles(const char *const data_dir)
{
    cJSON *const list = cJSON_CreateArray();
    char *const root = xasprintf("%s/profiles", data_dir);
    DIR *const dir = opendir(root);
    free(root);
    if (dir == NULL) {
        return list;
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (!valid_id(entry->d_name)) {
            continue;
        }
        cJSON *const profile = load_profile(data_dir, entry->d_name);
        if (profile != NULL) {
            set_str(profile, "id", entry->d_name);
            cJSON_AddItemToArray(list, profile);
        }
    }
    closedir(dir);
    return list;
}

// Whether a profile was deleted here and waits for the cloud to hear of it.
static bool is_deleted(const cJSON *const profile)
{
    return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(profile, "deleted"));
}

static void note_storage_mod(cJSON *const profile, const char *const mod)
{
    cJSON *mods = cJSON_GetObjectItemCaseSensitive(profile, "storageMods");
    if (!cJSON_IsArray(mods)) {
        mods = cJSON_CreateArray();
        set(profile, "storageMods", mods);
    }
    const cJSON *item;
    cJSON_ArrayForEach(item, mods)
    {
        if (cJSON_IsString(item) && strcmp(item->valuestring, mod) == 0) {
            return;
        }
    }
    cJSON_AddItemToArray(mods, cJSON_CreateString(mod));
}

static int compare_items(const void *const a, const void *const b)
{
    const PROFILE_ITEM *const x = a;
    const PROFILE_ITEM *const y = b;
    return strcmp(y->when, x->when);
}

PROFILE_LIST Cloud_ListProfiles(const char *const data_dir, const char *const title)
{
    PROFILE_LIST list = { 0 };
    cJSON *const all = load_profiles(data_dir);
    list.items = xcalloc((size_t)cJSON_GetArraySize(all) + 1, sizeof(PROFILE_ITEM));
    const cJSON *profile;
    cJSON_ArrayForEach(profile, all)
    {
        if (strcmp(str(profile, "title"), title) != 0 || is_deleted(profile)) {
            continue;
        }
        const char *const played = str(profile, "lastPlayedAt");
        const char *const created = str(profile, "createdAt");
        PROFILE_ITEM *const item = &list.items[list.count++];
        item->id = xstrdup(str(profile, "id"));
        item->name = xstrdup(str(profile, "name"));
        item->when = xstrdup(played ? played : created ? created : "");
        item->played = played != NULL;
        item->synced = str(profile, "cloud") != NULL;
    }
    cJSON_Delete(all);
    qsort(list.items, (size_t)list.count, sizeof(PROFILE_ITEM), compare_items);
    return list;
}

void Cloud_FreeProfiles(PROFILE_LIST *const list)
{
    for (int i = 0; i < list->count; i++) {
        free(list->items[i].id);
        free(list->items[i].name);
        free(list->items[i].when);
    }
    free(list->items);
    memset(list, 0, sizeof(*list));
}

char *Cloud_CreateProfile(const char *const data_dir, const GAME *const game, const char *const name)
{
    char *const id = new_uuid();
    if (id == NULL) {
        return NULL;
    }
    char *const now = now_iso();
    cJSON *const profile = cJSON_CreateObject();
    set_str(profile, "id", id);
    set_str(profile, "name", name);
    set_str(profile, "title", game->mod);
    set_str(profile, "mod", game->mod);
    set(profile, "engine", cJSON_CreateNumber(game->engine));
    // The web app's newest engine build, which the first sync settles.
    set_str(profile, "engineVersion", "");
    set_str(profile, "createdAt", now);
    set_str(profile, "lastPlayedAt", NULL);
    set_str(profile, "updatedAt", now);
    set(profile, "storageMods", cJSON_CreateArray());
    const bool ok = save_profile(data_dir, profile);
    cJSON_Delete(profile);
    free(now);
    if (!ok) {
        free(id);
        return NULL;
    }
    return id;
}

bool Cloud_MarkPlayed(const char *const data_dir, const char *const id)
{
    cJSON *const profile = load_profile(data_dir, id);
    if (profile == NULL) {
        return false;
    }
    char *const now = now_iso();
    set_str(profile, "lastPlayedAt", now);
    free(now);
    const bool ok = save_profile(data_dir, profile);
    cJSON_Delete(profile);
    return ok;
}

bool Cloud_RenameProfile(const char *const data_dir, const char *const id, const char *const name)
{
    cJSON *const profile = load_profile(data_dir, id);
    if (profile == NULL || is_deleted(profile)) {
        cJSON_Delete(profile);
        return false;
    }
    char *const now = now_iso();
    set_str(profile, "name", name);
    set_str(profile, "updatedAt", now);
    free(now);
    const bool ok = save_profile(data_dir, profile);
    cJSON_Delete(profile);
    return ok;
}

bool Cloud_DeleteProfile(const char *const data_dir, const char *const id)
{
    cJSON *const profile = load_profile(data_dir, id);
    if (profile == NULL) {
        return false;
    }
    char *const dir = profile_dir(data_dir, id);
    bool ok;
    if (str(profile, "cloud") == NULL) {
        // Never synced: nothing else knows of it.
        ok = remove_tree(dir);
    } else {
        // The saves go now; the marker stays for the sync.
        set_str(profile, "id", id);
        set(profile, "deleted", cJSON_CreateTrue());
        ok = save_profile(data_dir, profile);
        DIR *const handle = ok ? opendir(dir) : NULL;
        if (handle != NULL) {
            struct dirent *entry;
            while ((entry = readdir(handle)) != NULL) {
                if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0
                    || strcmp(entry->d_name, "profile.json") == 0) {
                    continue;
                }
                char *const path = xasprintf("%s/%s", dir, entry->d_name);
                remove_tree(path);
                free(path);
            }
            closedir(handle);
        }
    }
    free(dir);
    cJSON_Delete(profile);
    return ok;
}

char *Cloud_SavesDir(const char *const data_dir, const char *const id, const char *const mod)
{
    return xasprintf("%s/profiles/%s/%s/saves", data_dir, id, mod);
}

char *Cloud_SettingsDir(const char *const data_dir, const char *const id, const char *const mod)
{
    return xasprintf("%s/profiles/%s/%s/cfg", data_dir, id, mod);
}

// --------------------------------------------------------------- server

typedef struct {
    CLOUD_RESULT *result;
    char *account; // steam:<id>
} SYNC;

static void fail(SYNC *const sync, const NET_RESPONSE *const response, const char *const what)
{
    CLOUD_RESULT *const result = sync->result;
    if (response->status == 0) {
        result->offline = true;
        snprintf(result->message, sizeof(result->message),
                 "The server is out of reach; saves sync next time.");
        return;
    }
    const char *message = NULL;
    cJSON *const body = response->body ? cJSON_Parse(response->body) : NULL;
    message = str(body, "message");
    snprintf(result->message, sizeof(result->message), "%s: %s", what,
             message ? message : "the server refused");
    log_error("%s: HTTP %ld %s", what, response->status, response->body ? response->body : "");
    cJSON_Delete(body);
}

// A request with a JSON body, or none; the answer's JSON when it was 2xx, and
// the status in *status either way.
static cJSON *call(
    SYNC *const sync, const char *const method, const char *const path,
    const cJSON *const body, long *const status, cJSON **const error_body)
{
    char *const url = Api_Url(path);
    char *const text = body ? cJSON_PrintUnformatted(body) : NULL;
    NET_RESPONSE response;
    Net_Request(method, url, text, &response);
    free(text);
    free(url);
    *status = response.status;
    cJSON *json = NULL;
    if (response.status >= 200 && response.status < 300) {
        json = cJSON_Parse(response.body ? response.body : "");
    } else if (error_body != NULL && response.status >= 400) {
        *error_body = cJSON_Parse(response.body ? response.body : "");
    }
    if (json == NULL && !(error_body && *error_body)) {
        fail(sync, &response, path);
    }
    Net_FreeResponse(&response);
    return json;
}

static char *newest_engine(SYNC *const sync)
{
    long status;
    cJSON *const manifest = call(sync, "GET", "/engines/manifest.json", NULL, &status, NULL);
    const cJSON *const versions = cJSON_GetObjectItemCaseSensitive(manifest, "versions");
    const cJSON *const first = cJSON_GetArrayItem(versions, 0);
    char *const version = cJSON_IsString(first) ? xstrdup(first->valuestring) : NULL;
    cJSON_Delete(manifest);
    return version;
}

// --------------------------------------------------------- local saves

// Adds the files under dir (the path from the storage being prefix) to files.
static void scan_saves(const char *const dir, const char *const prefix, const int depth, cJSON *const files)
{
    DIR *const handle = opendir(dir);
    if (handle == NULL) {
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(handle)) != NULL) {
        if (entry->d_name[0] == '.') {
            continue;
        }
        char *const full = xasprintf("%s/%s", dir, entry->d_name);
        char *const path = xasprintf("%s/%s", prefix, entry->d_name);
        struct stat st;
        if (stat(full, &st) == 0) {
            if (S_ISDIR(st.st_mode) && depth < MAX_SAVE_DEPTH) {
                scan_saves(full, path, depth + 1, files);
            } else if (S_ISREG(st.st_mode) && valid_save_path(path)) {
                char *data;
                size_t size;
                if (read_file(full, &data, &size)) {
                    char hash[65];
                    sha256_hex(data, size, hash);
                    free(data);
                    cJSON *const file = cJSON_CreateObject();
                    set_str(file, "hash", hash);
                    set(file, "size", cJSON_CreateNumber((double)size));
                    set(file, "mtime",
                        cJSON_CreateNumber((double)st.st_mtim.tv_sec * 1000.0
                                           + (double)(st.st_mtim.tv_nsec / 1000000)));
                    cJSON_AddItemToObject(files, path, file);
                }
            }
        }
        free(path);
        free(full);
    }
    closedir(handle);
}

static bool write_save(const char *const storage, const char *const path, const void *const data,
                       const size_t size, const double mtime)
{
    char *const full = xasprintf("%s/%s", storage, path);
    bool ok = make_parent_dirs(full) && write_file_atomic(full, data, size);
    if (ok) {
        const struct timespec times[2] = {
            { .tv_nsec = UTIME_OMIT },
            { .tv_sec = (time_t)(mtime / 1000), .tv_nsec = (long)((int64_t)mtime % 1000) * 1000000 },
        };
        utimensat(AT_FDCWD, full, times, 0);
    }
    free(full);
    return ok;
}

// --------------------------------------------------------------- merge

static const char *hash_of(const cJSON *const files, const char *const path)
{
    return str(cJSON_GetObjectItemCaseSensitive(files, path), "hash");
}

static bool same(const char *const a, const char *const b)
{
    return (a == NULL && b == NULL) || (a != NULL && b != NULL && strcmp(a, b) == 0);
}

static void add_path(cJSON *const paths, const cJSON *const files)
{
    const cJSON *file;
    cJSON_ArrayForEach(file, files)
    {
        if (cJSON_GetObjectItemCaseSensitive(paths, file->string) == NULL) {
            cJSON_AddItemToObject(paths, file->string, cJSON_CreateTrue());
        }
    }
}

typedef struct {
    cJSON *result;      // path -> file
    cJSON *download;    // paths
    cJSON *remove;      // paths
    bool upload;
} MERGE;

// The web app's mergeSaves (src/cloud/merge.ts): a file only one side changed
// takes that change; one both changed keeps the newer copy, and a save beats
// its deletion.
static MERGE merge_saves(const cJSON *const local, const cJSON *const remote, const cJSON *const base)
{
    MERGE merge = {
        .result = cJSON_CreateObject(),
        .download = cJSON_CreateArray(),
        .remove = cJSON_CreateArray(),
    };
    cJSON *const paths = cJSON_CreateObject();
    add_path(paths, local);
    add_path(paths, remote);
    add_path(paths, base);
    const cJSON *entry;
    cJSON_ArrayForEach(entry, paths)
    {
        const char *const path = entry->string;
        const cJSON *const mine = cJSON_GetObjectItemCaseSensitive(local, path);
        const cJSON *const theirs = cJSON_GetObjectItemCaseSensitive(remote, path);
        const char *const mine_hash = hash_of(local, path);
        const char *const theirs_hash = hash_of(remote, path);
        const char *const base_hash = hash_of(base, path);
        if (same(mine_hash, theirs_hash)) {
            if (theirs != NULL) {
                cJSON_AddItemToObject(merge.result, path, cJSON_Duplicate(theirs, true));
            }
            continue;
        }
        const bool mine_changed = !same(mine_hash, base_hash);
        const bool theirs_changed = !same(theirs_hash, base_hash);
        bool take_mine;
        if (!mine_changed) {
            take_mine = false;
        } else if (!theirs_changed) {
            take_mine = true;
        } else if (mine == NULL) {
            take_mine = false;
        } else if (theirs == NULL) {
            take_mine = true;
        } else {
            take_mine = num(mine, "mtime") > num(theirs, "mtime");
        }
        if (!take_mine) {
            if (theirs == NULL) {
                cJSON_AddItemToArray(merge.remove, cJSON_CreateString(path));
            } else {
                cJSON_AddItemToObject(merge.result, path, cJSON_Duplicate(theirs, true));
                cJSON_AddItemToArray(merge.download, cJSON_CreateString(path));
            }
        } else {
            merge.upload = true;
            if (mine != NULL) {
                cJSON_AddItemToObject(merge.result, path, cJSON_Duplicate(mine, true));
            }
        }
    }
    cJSON_Delete(paths);
    return merge;
}

static void free_merge(MERGE *const merge)
{
    cJSON_Delete(merge->result);
    cJSON_Delete(merge->download);
    cJSON_Delete(merge->remove);
}

// ---------------------------------------------------------------- saves

static bool upload_file(SYNC *const sync, const char *const storage, const char *const path,
                        const char *const hash)
{
    char *const full = xasprintf("%s/%s", storage, path);
    char *data;
    size_t size;
    const bool read = read_file(full, &data, &size);
    free(full);
    if (!read) {
        return false;
    }
    char actual[65];
    sha256_hex(data, size, actual);
    if (strcmp(actual, hash) != 0) {
        // The game rewrote it since; the next sync sends the new one.
        free(data);
        return false;
    }
    char *const api = xasprintf("/api/cloud/files/%s", hash);
    char *const url = Api_Url(api);
    NET_RESPONSE response;
    Net_Send("PUT", url, "application/octet-stream", data, size, &response);
    const bool ok = response.status >= 200 && response.status < 300;
    if (!ok) {
        fail(sync, &response, "Sending a save");
    }
    Net_FreeResponse(&response);
    free(url);
    free(api);
    free(data);
    return ok;
}

static bool download_file(SYNC *const sync, const char *const storage, const char *const path,
                          const cJSON *const file)
{
    const char *const hash = str(file, "hash");
    if (hash == NULL || strlen(hash) != 64 || !valid_save_path(path)) {
        return false;
    }
    char *const api = xasprintf("/api/cloud/files/%s", hash);
    char *const url = Api_Url(api);
    NET_RESPONSE response;
    Net_Send("GET", url, NULL, NULL, 0, &response);
    bool ok = response.status == 200;
    if (ok) {
        char actual[65];
        sha256_hex(response.body ? response.body : "", response.body_size, actual);
        ok = strcmp(actual, hash) == 0
            && write_save(storage, path, response.body ? response.body : "",
                          response.body_size, num(file, "mtime"));
        if (!ok) {
            snprintf(sync->result->message, sizeof(sync->result->message),
                     "A save from the cloud could not be written.");
        }
    } else {
        fail(sync, &response, "Fetching a save");
    }
    Net_FreeResponse(&response);
    free(url);
    free(api);
    return ok;
}

// Merges a profile's saves for one mod with the cloud's.
static bool sync_saves(SYNC *const sync, cJSON *const profile, const char *const mod,
                       const cJSON *const remote_saves, const char *const data_dir)
{
    const char *const id = str(profile, "id");
    char *const storage = xasprintf("%s/profiles/%s/%s", data_dir, id, mod);
    char *const saves_dir = xasprintf("%s/saves", storage);
    char *const base_path = xasprintf("%s/cloud-base.json", storage);

    cJSON *const local = cJSON_CreateObject();
    scan_saves(saves_dir, "saves", 1, local);

    cJSON *const stored = read_json(base_path);
    double theirs_rev = num(remote_saves, "rev");
    // A cloud behind what was agreed on lost its data, or got an older copy
    // back: what it lacks was not deleted, and goes up again.
    const bool whole = same(str(stored, "account"), sync->account) && theirs_rev >= num(stored, "rev");
    const cJSON *const base = whole ? cJSON_GetObjectItemCaseSensitive(stored, "files") : NULL;

    cJSON *theirs = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(remote_saves, "files"), true);
    if (!cJSON_IsObject(theirs)) {
        cJSON_Delete(theirs);
        theirs = cJSON_CreateObject();
    }

    bool ok = false;
    for (int attempt = 0; attempt < 3; attempt++) {
        MERGE merge = merge_saves(local, theirs, base ? base : NULL);
        double agreed = theirs_rev;
        bool sent = true;
        if (merge.upload) {
            const cJSON *file;
            cJSON_ArrayForEach(file, merge.result)
            {
                const char *const hash = str(file, "hash");
                bool known = false;
                const cJSON *other;
                cJSON_ArrayForEach(other, theirs)
                {
                    known = known || same(str(other, "hash"), hash);
                }
                if (!known && cJSON_GetObjectItemCaseSensitive(local, file->string) != NULL
                    && !upload_file(sync, storage, file->string, hash)) {
                    sent = false;
                    break;
                }
            }
            if (sent) {
                cJSON *const request = cJSON_CreateObject();
                set(request, "baseRev", cJSON_CreateNumber(theirs_rev));
                set(request, "files", cJSON_Duplicate(merge.result, true));
                char *const path = xasprintf("/api/cloud/saves/%s/%s", id, mod);
                long status;
                cJSON *error = NULL;
                cJSON *const answer = call(sync, "PUT", path, request, &status, &error);
                free(path);
                cJSON_Delete(request);
                const cJSON *const conflict = cJSON_GetObjectItemCaseSensitive(error, "saves");
                if (answer != NULL) {
                    agreed = num(answer, "rev");
                } else if (status == 409 && cJSON_IsObject(conflict)) {
                    // Someone changed them first: merge again with theirs.
                    theirs_rev = num(conflict, "rev");
                    cJSON_Delete(theirs);
                    theirs = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(conflict, "files"), true);
                    if (!cJSON_IsObject(theirs)) {
                        cJSON_Delete(theirs);
                        theirs = cJSON_CreateObject();
                    }
                    sent = false;
                    cJSON_Delete(error);
                    free_merge(&merge);
                    continue;
                } else {
                    if (error != NULL) {
                        const char *const message = str(error, "message");
                        snprintf(sync->result->message, sizeof(sync->result->message),
                                 "%s", message ? message : "The cloud refused the saves.");
                    }
                    sent = false;
                }
                cJSON_Delete(error);
                cJSON_Delete(answer);
            }
        }
        if (!sent) {
            free_merge(&merge);
            break;
        }

        // A save that does not come whole stays as it is here, and as it was in
        // what was agreed on, so the next sync tries it again. The others are
        // settled: left unsettled, one that changes on another device later
        // could lose to this card's, and a deleted one come back.
        cJSON *const agreed_files = cJSON_Duplicate(merge.result, true);
        bool all_came = true;
        const cJSON *path;
        cJSON_ArrayForEach(path, merge.download)
        {
            const char *const name = path->valuestring;
            // Out of reach once is enough: each try would wait as long again.
            if (!sync->result->offline
                && download_file(sync, storage, name,
                                 cJSON_GetObjectItemCaseSensitive(merge.result, name))) {
                continue;
            }
            all_came = false;
            log_info("%s of %s did not come whole; the next sync tries it again", name, mod);
            const cJSON *const before = cJSON_GetObjectItemCaseSensitive(base, name);
            cJSON_DeleteItemFromObjectCaseSensitive(agreed_files, name);
            if (before != NULL) {
                cJSON_AddItemToObject(agreed_files, name, cJSON_Duplicate(before, true));
            }
        }
        cJSON_ArrayForEach(path, merge.remove)
        {
            if (valid_save_path(path->valuestring)) {
                char *const full = xasprintf("%s/%s", storage, path->valuestring);
                unlink(full);
                free(full);
            }
        }
        cJSON *const agreed_base = cJSON_CreateObject();
        set_str(agreed_base, "account", sync->account);
        set(agreed_base, "rev", cJSON_CreateNumber(agreed));
        set(agreed_base, "files", agreed_files);
        ok = write_json(base_path, agreed_base) && all_came;
        cJSON_Delete(agreed_base);
        if (cJSON_GetArraySize(merge.result) > 0) {
            note_storage_mod(profile, mod);
        }
        free_merge(&merge);
        break;
    }

    cJSON_Delete(theirs);
    cJSON_Delete(stored);
    cJSON_Delete(local);
    free(base_path);
    free(saves_dir);
    free(storage);
    return ok;
}

// ------------------------------------------------------------- profiles

static cJSON *meta_of(const cJSON *const profile)
{
    static const char *const keys[] = {
        "id", "name", "title", "mod", "engineVersion", "createdAt", "updatedAt",
    };
    cJSON *const meta = cJSON_CreateObject();
    for (size_t i = 0; i < ARRAY_SIZE(keys); i++) {
        set_str(meta, keys[i], str(profile, keys[i]));
    }
    set(meta, "engine", cJSON_CreateNumber(num(profile, "engine")));
    set_str(meta, "lastPlayedAt", str(profile, "lastPlayedAt"));
    return meta;
}

// Takes what the cloud knows of a profile that this device lacks.
static void adopt(cJSON *const profile, const cJSON *const there)
{
    if (later(str(there, "updatedAt"), str(profile, "updatedAt"))) {
        set_str(profile, "name", str(there, "name"));
        set_str(profile, "engineVersion", str(there, "engineVersion"));
        set_str(profile, "updatedAt", str(there, "updatedAt"));
    }
    if (later(str(there, "lastPlayedAt"), str(profile, "lastPlayedAt"))) {
        set_str(profile, "lastPlayedAt", str(there, "lastPlayedAt"));
    }
    if (later(str(profile, "createdAt"), str(there, "createdAt"))) {
        set_str(profile, "createdAt", str(there, "createdAt"));
    }
}

static const cJSON *find_profile(const cJSON *const profiles, const char *const id)
{
    const cJSON *profile;
    cJSON_ArrayForEach(profile, profiles)
    {
        if (same(str(profile, "id"), id)) {
            return profile;
        }
    }
    return NULL;
}

static void remove_profile(const char *const data_dir, const char *const id)
{
    char *const dir = profile_dir(data_dir, id);
    log_info("Removing profile %s: it was deleted from the cloud", id);
    remove_tree(dir);
    free(dir);
}

// Syncs one profile; false when it could not.
static bool sync_profile(SYNC *const sync, const char *const data_dir, cJSON *const profile,
                         const cJSON *const index, char **const engine_version)
{
    const char *const id = str(profile, "id");
    const cJSON *there = find_profile(cJSON_GetObjectItemCaseSensitive(index, "profiles"), id);
    cJSON *answer = NULL;

    if (there == NULL || later(str(profile, "updatedAt"), str(there, "updatedAt"))
        || later(str(profile, "lastPlayedAt"), str(there, "lastPlayedAt"))) {
        const char *const version = str(profile, "engineVersion");
        if (version == NULL || version[0] == '\0') {
            if (*engine_version == NULL) {
                *engine_version = newest_engine(sync);
            }
            if (*engine_version == NULL) {
                return false;
            }
            set_str(profile, "engineVersion", *engine_version);
        }
        cJSON *const meta = meta_of(profile);
        char *const path = xasprintf("/api/cloud/profiles/%s", id);
        long status;
        cJSON *error = NULL;
        answer = call(sync, "PUT", path, meta, &status, &error);
        free(path);
        cJSON_Delete(meta);
        cJSON_Delete(error);
        if (status == 410) {
            // Deleted from the cloud while this device kept it.
            if (same(str(profile, "cloud"), sync->account)) {
                remove_profile(data_dir, id);
                return true;
            }
            return false;
        }
        if (answer == NULL) {
            return false;
        }
        there = answer;
    }
    set_str(profile, "cloud", sync->account);
    adopt(profile, there);

    // The mods it keeps saves for, here and in the cloud.
    cJSON *const mods = cJSON_CreateObject();
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(profile, "storageMods"))
    {
        if (cJSON_IsString(item) && valid_mod(item->valuestring)
            && !cJSON_GetObjectItemCaseSensitive(mods, item->valuestring)) {
            cJSON_AddItemToObject(mods, item->valuestring, cJSON_CreateTrue());
        }
    }
    // And those it has a folder of saves for on this card: a game's first
    // saves are made here before the cloud or the profile knows of them.
    char *const dir = profile_dir(data_dir, id);
    DIR *const handle = opendir(dir);
    if (handle != NULL) {
        struct dirent *entry;
        while ((entry = readdir(handle)) != NULL) {
            char *const saves_dir = xasprintf("%s/%s/saves", dir, entry->d_name);
            if (valid_mod(entry->d_name) && dir_exists(saves_dir)
                && !cJSON_GetObjectItemCaseSensitive(mods, entry->d_name)) {
                cJSON_AddItemToObject(mods, entry->d_name, cJSON_CreateTrue());
            }
            free(saves_dir);
        }
        closedir(handle);
    }
    free(dir);
    const cJSON *const saves = cJSON_GetObjectItemCaseSensitive(there, "saves");
    cJSON_ArrayForEach(item, saves)
    {
        if (valid_mod(item->string) && !cJSON_GetObjectItemCaseSensitive(mods, item->string)) {
            cJSON_AddItemToObject(mods, item->string, cJSON_CreateTrue());
        }
    }

    bool ok = true;
    cJSON_ArrayForEach(item, mods)
    {
        if (!sync_saves(sync, profile, item->string,
                        cJSON_GetObjectItemCaseSensitive(saves, item->string), data_dir)) {
            ok = false;
            if (sync->result->offline) {
                break;
            }
        }
    }
    cJSON_Delete(mods);
    save_profile(data_dir, profile);
    cJSON_Delete(answer);
    return ok;
}

bool Cloud_Sync(const char *const data_dir, CLOUD_RESULT *const result)
{
    memset(result, 0, sizeof(*result));
    SYNC sync = { .result = result };
    long status;
    cJSON *const index = call(&sync, "GET", "/api/cloud", NULL, &status, NULL);
    if (index == NULL) {
        return false;
    }
    const cJSON *const account = cJSON_GetObjectItemCaseSensitive(index, "account");
    if (str(account, "id") == NULL) {
        snprintf(result->message, sizeof(result->message), "The cloud did not say whose it is.");
        cJSON_Delete(index);
        return false;
    }
    sync.account = xasprintf("%s:%s", str(account, "provider") ? str(account, "provider") : "steam",
                             str(account, "id"));
    const cJSON *const removed = cJSON_GetObjectItemCaseSensitive(index, "removedProfiles");

    // The cloud's profiles this device lacks come down, saves and all.
    cJSON *profiles = load_profiles(data_dir);
    const cJSON *there;
    cJSON_ArrayForEach(there, cJSON_GetObjectItemCaseSensitive(index, "profiles"))
    {
        const char *const id = str(there, "id");
        if (!valid_id(id) || !valid_mod(str(there, "title")) || !valid_mod(str(there, "mod"))
            || find_profile(profiles, id) != NULL) {
            continue;
        }
        cJSON *const profile = meta_of(there);
        set_str(profile, "cloud", sync.account);
        set(profile, "storageMods", cJSON_CreateArray());
        save_profile(data_dir, profile);
        cJSON_AddItemToArray(profiles, profile);
    }

    // The custom levels the cloud lists, for the launcher to offer, and
    // those installed here that it lacks, unless taken out of it.
    {
        const cJSON *const levels = cJSON_GetObjectItemCaseSensitive(index, "levels");
        char *const path = xasprintf("%s/cloud-levels.json", data_dir);
        if (cJSON_IsArray(levels)) {
            write_json(path, levels);
        }
        free(path);
        const cJSON *const removed_levels = cJSON_GetObjectItemCaseSensitive(index, "removedLevels");
        MY_LEVELS mine = Levels_ListMine(data_dir);
        for (int i = 0; i < mine.count; i++) {
            const char *const mod = mine.items[i].mod;
            bool listed = false;
            const cJSON *level;
            cJSON_ArrayForEach(level, levels)
            {
                listed = listed || same(str(level, "mod"), mod);
            }
            if (mine.items[i].installed && !listed && !cJSON_GetObjectItemCaseSensitive(removed_levels, mod)) {
                Levels_PutCloud(data_dir, mod, false);
            }
        }
        Levels_FreeMine(&mine);
    }

    char *engine_version = NULL;
    cJSON *profile;
    cJSON_ArrayForEach(profile, profiles)
    {
        const char *const id = str(profile, "id");
        const char *const linked = str(profile, "cloud");
        if (linked != NULL && strcmp(linked, sync.account) != 0) {
            continue; // Another account's.
        }
        if (cJSON_GetObjectItemCaseSensitive(removed, id) != NULL) {
            if (linked != NULL) {
                remove_profile(data_dir, id);
            }
            continue;
        }
        if (is_deleted(profile)) {
            // Deleted here: the cloud deletes it too, then the marker goes.
            char *const path = xasprintf("/api/cloud/profiles/%s", id);
            long status;
            cJSON *error = NULL;
            cJSON *const answer = call(&sync, "DELETE", path, NULL, &status, &error);
            free(path);
            if (answer != NULL || status == 404 || status == 410) {
                char *const dir = profile_dir(data_dir, id);
                log_info("Removed profile %s: deleted from the cloud as well", id);
                remove_tree(dir);
                free(dir);
            } else {
                if (error != NULL && result->message[0] == '\0') {
                    snprintf(result->message, sizeof(result->message), "%s",
                             str(error, "message") ? str(error, "message") : "A profile was not deleted.");
                }
                result->failed++;
            }
            cJSON_Delete(answer);
            cJSON_Delete(error);
            if (result->offline) {
                break;
            }
            continue;
        }
        if (!sync_profile(&sync, data_dir, profile, index, &engine_version)) {
            result->failed++;
            if (result->offline) {
                break;
            }
        }
    }

    free(engine_version);
    cJSON_Delete(profiles);
    cJSON_Delete(index);
    free(sync.account);
    if (result->failed > 0 && result->message[0] == '\0') {
        snprintf(result->message, sizeof(result->message), "Some saves did not sync.");
    }
    return result->failed == 0 && !result->offline;
}
