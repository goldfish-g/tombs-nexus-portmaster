// The cloud sync of src/cloud.c, on a few cards, against a cloud in memory
// that keeps the server's rules (trx-suite's server/src/cloud-routes.ts).
// Run by tests/run.sh; prints what each card holds and how much was wrong.

#include "../src/cloud.c"

#include <time.h>

#define PROFILE "11111111-aaaa"
#define MOD "tr2-gm"
#define SLOTS 6

typedef enum {
    WHOLE,
    OTHER_BYTES, // damaged on the server's disk
    CUT_SHORT,   // there, or on the way
    GONE,
} STATE;

static cJSON *m_Cloud = NULL; // profiles and removed, by id
static cJSON *m_Files = NULL; // contents, by hash
static char m_BadHash[65] = "";
static STATE m_BadState = WHOLE;
static bool m_Offline = false;
static int m_FetchesLeft = -1; // before the line drops; -1 for any number
static int m_Fetches = 0;
static int m_ListsSent = 0;

static const char *m_Root = NULL;
static int m_Case = 0;
static int m_Wrong = 0;

// ------------------------------------------------------------ the cloud

static cJSON *child(cJSON *const parent, const char *const key)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(parent, key);
    if (item == NULL) {
        item = cJSON_CreateObject();
        cJSON_AddItemToObject(parent, key, item);
    }
    return item;
}

static void empty_cloud(void)
{
    cJSON_Delete(m_Cloud);
    cJSON_Delete(m_Files);
    m_Cloud = cJSON_CreateObject();
    m_Files = cJSON_CreateObject();
}

static void answer(NET_RESPONSE *const response, const long status, cJSON *const json)
{
    response->status = status;
    response->body = json ? cJSON_PrintUnformatted(json) : NULL;
    response->body_size = response->body ? strlen(response->body) : 0;
    cJSON_Delete(json);
}

static const char *stored_file(const char *const hash)
{
    return m_BadState == GONE && same(hash, m_BadHash) ? NULL : str(m_Files, hash);
}

static void put_profile(const char *const id, const cJSON *const meta, NET_RESPONSE *const response)
{
    cJSON *const profiles = child(m_Cloud, "profiles");
    if (cJSON_GetObjectItemCaseSensitive(child(m_Cloud, "removed"), id) != NULL) {
        answer(response, 410, cJSON_Parse("{\"error\":\"removed\"}"));
        return;
    }
    cJSON *const old = cJSON_DetachItemFromObjectCaseSensitive(profiles, id);
    cJSON *const profile = cJSON_Duplicate(meta, true);
    cJSON *const saves = old ? cJSON_DetachItemFromObjectCaseSensitive(old, "saves") : NULL;
    cJSON_AddItemToObject(profile, "saves", saves ? saves : cJSON_CreateObject());
    cJSON_AddItemToObject(profiles, id, profile);
    cJSON_Delete(old);
    answer(response, 200, cJSON_Duplicate(profile, true));
}

static void put_saves(
    const char *const id, const char *const mod, const cJSON *const request,
    NET_RESPONSE *const response)
{
    cJSON *const profile = cJSON_GetObjectItemCaseSensitive(child(m_Cloud, "profiles"), id);
    if (profile == NULL) {
        answer(response, 404, cJSON_Parse("{\"error\":\"unknown_profile\"}"));
        return;
    }
    cJSON *const saves = child(profile, "saves");
    const cJSON *const now = cJSON_GetObjectItemCaseSensitive(saves, mod);
    const cJSON *const files = cJSON_GetObjectItemCaseSensitive(request, "files");
    const cJSON *file;
    cJSON_ArrayForEach(file, files)
    {
        // One the list has already may stay in it when the disk lost it.
        const char *const hash = str(file, "hash");
        if (stored_file(hash) == NULL
            && !same(hash_of(cJSON_GetObjectItemCaseSensitive(now, "files"), file->string), hash)) {
            answer(response, 400, cJSON_Parse("{\"error\":\"missing_file\"}"));
            return;
        }
    }
    if (num(request, "baseRev") != num(now, "rev")) {
        cJSON *const conflict = cJSON_CreateObject();
        cJSON_AddItemToObject(conflict, "saves",
                              now ? cJSON_Duplicate(now, true) : cJSON_Parse("{\"rev\":0,\"files\":{}}"));
        answer(response, 409, conflict);
        return;
    }
    m_ListsSent++;
    cJSON *const next = cJSON_CreateObject();
    cJSON_AddNumberToObject(next, "rev", num(now, "rev") + 1);
    cJSON_AddItemToObject(next, "files", cJSON_Duplicate(files, true));
    cJSON_DeleteItemFromObjectCaseSensitive(saves, mod);
    cJSON_AddItemToObject(saves, mod, next);
    answer(response, 200, cJSON_Duplicate(next, true));
}

static void get_index(NET_RESPONSE *const response)
{
    cJSON *const index = cJSON_CreateObject();
    cJSON *const list = cJSON_CreateArray();
    const cJSON *profile;
    cJSON_ArrayForEach(profile, child(m_Cloud, "profiles"))
    {
        cJSON_AddItemToArray(list, cJSON_Duplicate(profile, true));
    }
    cJSON_AddItemToObject(index, "account", cJSON_Parse("{\"provider\":\"steam\",\"id\":\"1\"}"));
    cJSON_AddItemToObject(index, "profiles", list);
    cJSON_AddItemToObject(index, "removedProfiles", cJSON_Duplicate(child(m_Cloud, "removed"), true));
    answer(response, 200, index);
}

bool Net_Request(
    const char *const method, const char *const url, const char *const json_body,
    NET_RESPONSE *const response)
{
    memset(response, 0, sizeof(*response));
    if (m_Offline) {
        return false;
    }
    cJSON *const body = json_body ? cJSON_Parse(json_body) : NULL;
    char id[80];
    char mod[80];
    if (strcmp(url, "/engines/manifest.json") == 0) {
        answer(response, 200, cJSON_Parse("{\"versions\":[\"1.13\"]}"));
    } else if (strcmp(url, "/api/cloud") == 0) {
        get_index(response);
    } else if (sscanf(url, "/api/cloud/profiles/%79s", id) == 1) {
        if (strcmp(method, "DELETE") == 0) {
            cJSON_DeleteItemFromObjectCaseSensitive(child(m_Cloud, "profiles"), id);
            cJSON_AddStringToObject(child(m_Cloud, "removed"), id, "now");
            answer(response, 200, cJSON_CreateObject());
        } else {
            put_profile(id, body, response);
        }
    } else if (sscanf(url, "/api/cloud/saves/%79[^/]/%79s", id, mod) == 2) {
        put_saves(id, mod, body, response);
    } else {
        answer(response, 404, NULL);
    }
    cJSON_Delete(body);
    return true;
}

bool Net_Send(
    const char *const method, const char *const url, const char *const content_type,
    const void *const body, const size_t body_size, NET_RESPONSE *const response)
{
    memset(response, 0, sizeof(*response));
    const bool fetch = strcmp(method, "GET") == 0;
    if (fetch) {
        m_Fetches++;
        if (m_FetchesLeft == 0) {
            m_Offline = true;
        } else if (m_FetchesLeft > 0) {
            m_FetchesLeft--;
        }
    }
    if (m_Offline) {
        return false;
    }
    const char *const hash = strrchr(url, '/') + 1;
    if (!fetch) {
        char *const text = xasprintf("%.*s", (int)body_size, (const char *)body);
        cJSON_DeleteItemFromObjectCaseSensitive(m_Files, hash);
        cJSON_AddStringToObject(m_Files, hash, text);
        free(text);
        response->status = 204;
        return true;
    }
    const char *const text = stored_file(hash);
    if (text == NULL) {
        answer(response, 404, cJSON_Parse("{\"message\":\"The cloud has no such file.\"}"));
        return true;
    }
    response->status = 200;
    response->body = xstrdup(text);
    response->body_size = strlen(text);
    if (same(hash, m_BadHash) && m_BadState == OTHER_BYTES) {
        response->body[0] = '?';
    } else if (same(hash, m_BadHash) && m_BadState == CUT_SHORT) {
        response->body_size--;
        return false; // As curl ends it: the status came, the rest did not.
    }
    return true;
}

void Net_FreeResponse(NET_RESPONSE *const response)
{
    free(response->body);
    memset(response, 0, sizeof(*response));
}

char *Api_Url(const char *const path)
{
    return xstrdup(path);
}

MY_LEVELS Levels_ListMine(const char *const data_dir)
{
    return (MY_LEVELS) { 0 };
}

void Levels_FreeMine(MY_LEVELS *const levels)
{
}

bool Levels_PutCloud(const char *const data_dir, const char *const mod, const bool remove)
{
    return true;
}

// ------------------------------------------------------------- the cards

static char *card_dir(const char card)
{
    return xasprintf("%s/%d/%c", m_Root, m_Case, card);
}

static char *slot_name(const int slot)
{
    return xasprintf("saves/save_trgm_%02d.dat", slot);
}

static char *slot_path(const char card, const int slot)
{
    char *const dir = card_dir(card);
    char *const name = slot_name(slot);
    char *const path = xasprintf("%s/profiles/%s/%s/%s", dir, PROFILE, MOD, name);
    free(name);
    free(dir);
    return path;
}

// Saves in a slot, each save a second after the one before. Card F's clock is
// ten years ahead.
static void save(const char card, const int slot, const char *const text)
{
    static int second = 0;
    const time_t when = 1700000000 + ++second + (card == 'F' ? 315360000 : 0);
    char *const path = slot_path(card, slot);
    make_parent_dirs(path);
    write_file_atomic(path, text, strlen(text));
    const struct timespec times[2] = { { .tv_sec = when }, { .tv_sec = when } };
    utimensat(AT_FDCWD, path, times, 0);
    free(path);
}

static void delete_save(const char card, const int slot)
{
    char *const path = slot_path(card, slot);
    unlink(path);
    free(path);
}

static bool sync_card(const char card)
{
    char *const dir = card_dir(card);
    CLOUD_RESULT result;
    m_Fetches = 0;
    const bool ok = Cloud_Sync(dir, &result);
    free(dir);
    if (!ok) {
        printf("       %c is told: %s\n", card, result.message);
    }
    return ok;
}

static void check(const bool ok, const char *const format, ...)
{
    va_list args;
    va_start(args, format);
    printf("  %s ", ok ? "ok   " : "WRONG");
    vprintf(format, args);
    printf("\n");
    va_end(args);
    m_Wrong += !ok;
}

// Compares what a card holds with "0=a0 1=a1 ".
static void card_holds(const char card, const char *const want)
{
    char got[200] = "";
    for (int slot = 0; slot < SLOTS; slot++) {
        char *const path = slot_path(card, slot);
        char *text;
        if (read_file(path, &text, NULL)) {
            snprintf(got + strlen(got), sizeof(got) - strlen(got), "%d=%s ", slot, text);
            free(text);
        }
        free(path);
    }
    const bool ok = strcmp(got, want) == 0;
    check(ok, "%c holds %s%s%s", card, *got ? got : "nothing ", ok ? "" : "rather than ", ok ? "" : want);
}

static const cJSON *cloud_files(void)
{
    const cJSON *const profile = cJSON_GetObjectItemCaseSensitive(child(m_Cloud, "profiles"), PROFILE);
    const cJSON *const saves = cJSON_GetObjectItemCaseSensitive(profile, "saves");
    return cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(saves, MOD), "files");
}

static void cloud_holds(const char *const want)
{
    char got[200] = "";
    for (int slot = 0; slot < SLOTS; slot++) {
        char *const name = slot_name(slot);
        const char *const hash = hash_of(cloud_files(), name);
        if (hash != NULL) {
            snprintf(got + strlen(got), sizeof(got) - strlen(got), "%d=%s ", slot, str(m_Files, hash));
        }
        free(name);
    }
    const bool ok = strcmp(got, want) == 0;
    check(ok, "the cloud holds %s%s%s", *got ? got : "nothing ", ok ? "" : "rather than ", ok ? "" : want);
}

// The file the cloud lists for a slot is not what it should be from now on.
static void spoil(const int slot, const STATE state)
{
    char *const name = slot_name(slot);
    snprintf(m_BadHash, sizeof(m_BadHash), "%s", hash_of(cloud_files(), name));
    m_BadState = state;
    free(name);
}

static void begin(const char *const format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    printf("\n");
    va_end(args);

    m_Case++;
    empty_cloud();
    m_BadState = WHOLE;
    m_Offline = false;
    m_FetchesLeft = -1;

    char *const dir = card_dir('A');
    char *const path = xasprintf("%s/profiles/%s/profile.json", dir, PROFILE);
    make_parent_dirs(path);
    free(path);
    cJSON *const profile = cJSON_Parse(
        "{\"id\":\"" PROFILE "\",\"name\":\"Lara\",\"title\":\"" MOD "\",\"mod\":\"" MOD "\",\"engine\":2,"
        "\"engineVersion\":\"\",\"createdAt\":\"2026-12-01\",\"updatedAt\":\"2026-12-01\"}");
    save_profile(dir, profile);
    cJSON_Delete(profile);
    free(dir);
}

// Slots 0 and 1, on card A, in the cloud and on another card.
static void begin_shared(const char other, const char *const name)
{
    begin("%s", name);
    save('A', 0, "a0");
    sync_card('A');
    save('A', 1, "a1");
    sync_card('A');
    sync_card(other);
}

// ------------------------------------------------------ the cloud's losses

static void test_lost_cloud(void)
{
    begin_shared('B', "The cloud's data is gone, A syncs first");
    empty_cloud();
    sync_card('A');
    cloud_holds("0=a0 1=a1 ");
    sync_card('B');
    sync_card('A');
    card_holds('A', "0=a0 1=a1 ");
    card_holds('B', "0=a0 1=a1 ");

    begin_shared('B', "The cloud's data is gone, B played meanwhile and syncs first");
    empty_cloud();
    save('B', 2, "b2");
    sync_card('B');
    sync_card('A');
    card_holds('A', "0=a0 1=a1 2=b2 ");
    card_holds('B', "0=a0 1=a1 2=b2 ");
    cloud_holds("0=a0 1=a1 2=b2 ");

    for (int first = 'A'; first <= 'B'; first++) {
        begin_shared('B', first == 'A' ? "An older copy comes back, A syncs first"
                                       : "An older copy comes back, B syncs first");
        cJSON *const cloud = cJSON_Duplicate(m_Cloud, true);
        cJSON *const files = cJSON_Duplicate(m_Files, true);
        save('A', 2, "a2");
        save('A', 0, "a0new");
        sync_card('A');
        sync_card('B');
        empty_cloud();
        cJSON_Delete(m_Cloud);
        cJSON_Delete(m_Files);
        m_Cloud = cloud;
        m_Files = files;
        sync_card(first);
        sync_card(first == 'A' ? 'B' : 'A');
        card_holds('A', "0=a0new 1=a1 2=a2 ");
        card_holds('B', "0=a0new 1=a1 2=a2 ");
        cloud_holds("0=a0new 1=a1 2=a2 ");
    }

    begin_shared('B', "A new card after the cloud's data was gone");
    empty_cloud();
    sync_card('A');
    sync_card('C');
    card_holds('C', "0=a0 1=a1 ");
}

static void test_deletions(void)
{
    begin_shared('B', "A save deleted on A stays deleted, B played offline");
    delete_save('A', 0);
    sync_card('A');
    save('B', 3, "b3");
    sync_card('B');
    sync_card('A');
    card_holds('A', "1=a1 3=b3 ");
    card_holds('B', "1=a1 3=b3 ");
    cloud_holds("1=a1 3=b3 ");

    begin_shared('B', "Every save deleted on A");
    delete_save('A', 0);
    delete_save('A', 1);
    sync_card('A');
    sync_card('B');
    card_holds('B', "");
    cloud_holds("");

    begin_shared('B', "The profile deleted on A");
    char *const dir = card_dir('A');
    Cloud_DeleteProfile(dir, PROFILE);
    free(dir);
    sync_card('A');
    sync_card('B');
    card_holds('A', "");
    card_holds('B', "");

    begin_shared('B', "Nothing changed, and a new card: no list is sent");
    m_ListsSent = 0;
    sync_card('A');
    sync_card('B');
    sync_card('C');
    card_holds('C', "0=a0 1=a1 ");
    check(m_ListsSent == 0, "%d lists sent", m_ListsSent);
}

// ------------------------------------------------- one save that is no good

static const char *const m_StateNames[] = { "whole", "damaged", "cut short", "gone" };

static char *three(const char *const texts[3], const int without)
{
    char text[60] = "";
    for (int slot = 0; slot < 3; slot++) {
        if (slot != without) {
            snprintf(text + strlen(text), sizeof(text) - strlen(text), "%d=%s ", slot, texts[slot]);
        }
    }
    return xstrdup(text);
}

// One of three saves does not come, whichever place it has in the list.
static void test_bad_save(void)
{
    static const char *const old[3] = { "old0", "old1", "old2" };
    static const char *const new[3] = { "new0", "new1", "new2" };
    for (STATE state = OTHER_BYTES; state <= GONE; state++) {
        for (int bad = 0; bad < 3; bad++) {
            begin("Slot %d is %s: an empty card, and one with older saves", bad, m_StateNames[state]);
            for (int slot = 0; slot < 3; slot++) {
                save('A', slot, old[slot]);
            }
            sync_card('A');
            sync_card('B');
            for (int slot = 0; slot < 3; slot++) {
                save('A', slot, new[slot]);
            }
            sync_card('A');
            spoil(bad, state);

            const char *mixed[3] = { new[0], new[1], new[2] };
            mixed[bad] = old[bad];
            char *const others = three(new, bad);
            char *const kept = three(mixed, -1);
            char *const all = three(new, -1);
            check(!sync_card('C'), "C is not told that all is well");
            check(m_Fetches == 3, "%d of 3 asked for", m_Fetches);
            card_holds('C', others);
            check(!sync_card('B'), "B is not told that all is well");
            card_holds('B', kept);
            sync_card('B');
            check(m_Fetches == 1, "%d asked for the second time, the one that lacks", m_Fetches);
            cloud_holds(all);

            m_BadState = WHOLE;
            check(sync_card('B') && sync_card('C'), "all is well once it is whole again");
            card_holds('B', all);
            card_holds('C', all);
            free(others);
            free(kept);
            free(all);
        }
    }
}

// While one save does not come, the others go on between the devices. F, whose
// clock is ahead, would win every save that both seem to have changed.
static void test_others_go_on(void)
{
    for (STATE state = OTHER_BYTES; state <= GONE; state++) {
        begin_shared('F', "A save is no good; on another device one is made and one deleted");
        printf("  (it is %s)\n", m_StateNames[state]);
        save('A', 0, "a0new");
        sync_card('A');
        spoil(0, state);
        save('F', 2, "f2");
        save('F', 3, "f3");
        sync_card('F');
        card_holds('F', "0=a0 1=a1 2=f2 3=f3 ");
        sync_card('A');
        card_holds('A', "0=a0new 1=a1 2=f2 3=f3 ");

        save('A', 2, "a2");
        delete_save('A', 3);
        save('A', 4, "a4");
        sync_card('A');
        sync_card('F');
        card_holds('F', "0=a0 1=a1 2=a2 4=a4 ");
        cloud_holds("0=a0new 1=a1 2=a2 4=a4 ");
        sync_card('A');
        card_holds('A', "0=a0new 1=a1 2=a2 4=a4 ");

        m_BadState = WHOLE;
        sync_card('F');
        card_holds('F', "0=a0new 1=a1 2=a2 4=a4 ");
    }

    begin_shared('F', "A save is no good, and the card's own is played on");
    save('A', 0, "a0new");
    sync_card('A');
    spoil(0, OTHER_BYTES);
    sync_card('F');
    save('F', 0, "f0");
    check(sync_card('F'), "the newer one goes up, and all is well");
    sync_card('A');
    card_holds('A', "0=f0 1=a1 ");
    card_holds('F', "0=f0 1=a1 ");
}

// The line drops while the saves come: no more are tried, and what was sent
// before is settled.
static void test_line_drops(void)
{
    for (int came = 0; came < 3; came++) {
        begin("The line drops after %d of 3 saves", came);
        for (int slot = 0; slot < 3; slot++) {
            save('A', slot, "old");
        }
        sync_card('A');
        sync_card('F');
        save('A', 0, "new0");
        save('A', 1, "new1");
        save('A', 2, "new2");
        sync_card('A');
        save('F', 3, "f3");
        save('F', 4, "f4");
        m_FetchesLeft = came;
        check(!sync_card('F'), "F is told");
        check(m_Fetches == came + 1, "%d asked for", m_Fetches);
        m_Offline = false;
        m_FetchesLeft = -1;

        sync_card('A');
        save('A', 3, "a3");
        delete_save('A', 4);
        sync_card('A');
        check(sync_card('F'), "all is well with the line back");
        card_holds('F', "0=new0 1=new1 2=new2 3=a3 ");
        cloud_holds("0=new0 1=new1 2=new2 3=a3 ");
    }
}

int main(const int argc, char **const argv)
{
    setlinebuf(stdout);
    m_Root = argv[1];
    test_lost_cloud();
    test_deletions();
    test_bad_save();
    test_others_go_on();
    test_line_drops();
    empty_cloud();
    cJSON_Delete(m_Cloud);
    cJSON_Delete(m_Files);
    printf("%d wrong\n", m_Wrong);
    return m_Wrong != 0;
}
