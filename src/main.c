// Tombs Nexus for PortMaster: the launcher's menu.
//
// It signs the device in, lists the games the server offers, downloads them
// and, when the player picks one, writes the mod to play and the folder of
// the profile's saves into --out, one per line, and exits; the port's script
// runs TRX and starts the launcher again after. Cloud saves sync when it
// starts, so right after a game, and before a game starts.
//
// Exit codes: 0 to play what --out names, 1 to quit, 2 on a fatal error.

#include "api.h"
#include "cloud.h"
#include "crash.h"
#include "gfx.h"
#include "input.h"
#include "install.h"
#include "levels.h"
#include "settings.h"
#include "stats.h"
#include "net.h"
#include "task.h"
#include "util.h"

#include <SDL.h>
#include <qrcodegen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define EXIT_PLAY 0
#define EXIT_QUIT 1
#define EXIT_FATAL 2

#define POLL_EVERY_MS 2000

// tombs.nexus' colours (trx-suite's src/ui/brand): the night, the stone's
// cream, and the plumb bob's orange as the one accent.
static const COLOR COLOR_BACKGROUND = { 20, 17, 15, 255 };
static const COLOR COLOR_PANEL = { 33, 29, 25, 255 };
static const COLOR COLOR_LINE = { 52, 46, 39, 255 };
static const COLOR COLOR_SELECTED = { 62, 47, 29, 255 };
static const COLOR COLOR_GOLD = { 240, 163, 60, 255 };
static const COLOR COLOR_TEXT = { 232, 220, 198, 255 };
static const COLOR COLOR_DIM = { 158, 146, 126, 255 };
// tombs.nexus' logo, from beside the font: the arch, and the wordmark
// apart, each drawn at the size it was made for so it stays sharp.
static GFX_IMAGE *m_LogoMark = NULL;
static GFX_IMAGE *m_LogoWord = NULL;

static const COLOR COLOR_ERROR = { 232, 112, 96, 255 };
static const COLOR COLOR_WHITE = { 255, 255, 255, 255 };
static const COLOR COLOR_BLACK = { 0, 0, 0, 255 };

typedef enum {
    SCREEN_HOME,
    SCREEN_PAIR,
    SCREEN_DOWNLOAD,
    SCREEN_PROFILES,
    SCREEN_LEVEL,
    SCREEN_KEYBOARD,
    SCREEN_CONVERT,
    SCREEN_DELETE_PROFILE,
    SCREEN_UNINSTALL,
    SCREEN_NO_TRX,
} SCREEN;

typedef enum {
    JOB_NONE,
    JOB_REFRESH,
    JOB_PAIR_START,
    JOB_PAIR_POLL,
    JOB_DOWNLOAD,
    JOB_PREPARE,
    JOB_LEVELS,
    JOB_DETAILS,
    JOB_PICTURE,
    JOB_PACKAGE,
    JOB_UNINSTALL,
} JOB;

typedef enum {
    TAB_GAMES,
    TAB_MINE,
    TAB_BROWSE,
    TAB_COUNT,
} TAB;

static const char *const TAB_NAMES[TAB_COUNT] = { "Games", "My levels", "TRCustoms" };

// What a job reads and writes; the menu touches it only while no job runs.
typedef struct {
    // in
    char *state;
    GAME game;
    bool signed_in;
    // A custom level being fetched: what to ask for, and what came.
    int level_id;
    char *level_mod;
    char *level_title;
    char *level_summary;
    PACKAGE_STATUS package;
    // A page of TRCustoms' levels.
    int levels_game;
    int levels_page;
    LEVEL_SORT levels_sort;
    char *levels_search;
    unsigned generation;
    char *picture_path;
    // out
    bool ok;
    char *catalog_json;
    char *account;
    char *url;
    char *token;
    PAIR_STATUS pair;
    char message[256];
    // Cloud saves, when signed in.
    bool synced;
    CLOUD_RESULT sync;
    LEVEL_LIST levels;
    LEVEL_DETAILS details;
    PICTURE picture;
} JOB_IO;

static struct {
    char *data_dir;
    char *trx_dir;
    char *out_path;
    char *root; // data/trx

    SCREEN screen;
    JOB job;
    JOB_IO io;
    bool quit;
    int exit_code;
    char *play_mod;
    char *play_saves;
    char *play_settings;
    int play_engine;
    // TRCustoms' id of the level played, or 0.
    int play_level;

    PROFILE_LIST profiles;
    int profile_selected;
    GAME profiles_game;
    SCREEN profiles_back;

    // A game being taken off the card.
    GAME uninstall_game;
    int64_t uninstall_size;
    SCREEN uninstall_back;

    TAB tab;
    MY_LEVELS mine;
    int mine_selected;

    // TRCustoms, as browsed: one game's levels, a page at a time.
    LEVEL_LIST browse;
    int browse_selected;
    int browse_game; // 1-3
    LEVEL_SORT browse_sort;
    char search[48];
    bool browse_loaded;
    unsigned browse_generation;
    GFX_IMAGE *preview;
    char *preview_path;
    Uint32 selection_moved;

    // A level's page.
    LEVEL level;
    LEVEL_DETAILS details;
    bool details_loaded;
    char *level_mod; // its directory, when the cloud or this card has one
    SCREEN level_back;
    int picture_index; // 0 the cover, then the screenshots
    GFX_IMAGE *picture;
    char *picture_path;
    int scroll;

    // The keyboard: for searching TRCustoms, or naming a profile.
    bool naming; // a profile, rename_id
    char *rename_id;
    bool capitals;
    char typed[128];
    int key_row;
    int key_col;

    // A level being converted on the server.
    LEVEL convert_level;
    char *convert_mod;
    PACKAGE_STATUS convert;
    Uint32 next_convert_poll;
    SCREEN convert_back;

    CATALOG catalog;
    bool online;
    bool refreshed;
    char *account;
    int selected;

    char status[256];
    bool status_is_error;
    Uint32 status_until;

    char *pair_url;
    char *pair_state;
    uint8_t qr[qrcodegen_BUFFER_LEN_MAX];
    bool qr_ok;
    Uint32 next_poll;

    char *download_name;
    SDL_atomic_t unpacking;
} m;

// ------------------------------------------------------------------ state

static void set_status(const bool is_error, const char *const fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(m.status, sizeof(m.status), fmt, args);
    va_end(args);
    m.status_is_error = is_error;
    m.status_until = SDL_GetTicks() + 6000;
    (is_error ? log_error : log_info)("%s", m.status);
}

static char *data_path(const char *const name)
{
    return xasprintf("%s/%s", m.data_dir, name);
}

static void load_session(void)
{
    char *const path = data_path("session");
    char *token;
    if (read_file(path, &token, NULL)) {
        token[strcspn(token, "\r\n")] = '\0';
        Net_SetSession(token);
        free(token);
    }
    free(path);
}

static void save_session(const char *const token)
{
    char *const path = data_path("session");
    if (token == NULL) {
        unlink(path);
    } else if (!write_file_atomic(path, token, strlen(token))) {
        set_status(true, "Could not save the sign-in.");
    }
    free(path);
    Net_SetSession(token);
}

static void use_catalog(const char *const json)
{
    CATALOG fresh;
    if (!Api_ParseCatalog(json, &fresh)) {
        return;
    }
    Api_FreeCatalog(&m.catalog);
    m.catalog = fresh;
    if (m.selected >= m.catalog.count) {
        m.selected = m.catalog.count > 0 ? m.catalog.count - 1 : 0;
    }
}

static void load_cached_catalog(void)
{
    char *const path = data_path("catalog.json");
    char *json;
    if (read_file(path, &json, NULL)) {
        use_catalog(json);
        free(json);
    }
    free(path);
}

static GAME *selected_game(void)
{
    return m.catalog.count > 0 ? &m.catalog.games[m.selected] : NULL;
}

// ------------------------------------------------------------------- jobs

static int job_refresh(void *const unused)
{
    (void)unused;
    API_ERROR error = { { 0 } };
    m.io.ok = Api_FetchMe(&m.io.account, &error)
        && Api_FetchCatalog(&m.io.catalog_json, &error);
    snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
    if (m.io.ok && m.io.account != NULL) {
        m.io.synced = Cloud_Sync(m.data_dir, &m.io.sync);
    }
    Stats_Flush();
    return 0;
}

static int job_pair_start(void *const unused)
{
    (void)unused;
    API_ERROR error = { { 0 } };
    m.io.ok = Api_PairStart(&m.io.url, &m.io.state, &error);
    snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
    return 0;
}

static int job_pair_poll(void *const unused)
{
    (void)unused;
    API_ERROR error = { { 0 } };
    m.io.pair = Api_PairPoll(m.io.state, &m.io.token, &m.io.account, &error);
    snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
    return 0;
}

static int on_download_progress(void *const user, const int64_t done, const int64_t total)
{
    (void)user;
    Task_SetProgress(done / 1024, total / 1024);
    return Task_IsCancelled();
}

static int on_unpack_progress(const int share)
{
    Task_SetProgress(share, 1000);
    return Task_IsCancelled();
}

static int job_download(void *const unused)
{
    (void)unused;
    const GAME *const game = &m.io.game;
    char *const zip_path = xasprintf("%s/downloads/%s.zip", m.data_dir, game->id);
    char *const url = Api_Url(game->url);
    NET_RESPONSE response;
    m.io.ok = Net_Download(url, zip_path, on_download_progress, NULL, &response);
    if (!m.io.ok) {
        if (Task_IsCancelled()) {
            snprintf(m.io.message, sizeof(m.io.message),
                     "Download paused; it carries on from here next time.");
        } else if (response.status == 403) {
            snprintf(m.io.message, sizeof(m.io.message),
                     "Your Steam account does not own %s.", game->name);
        } else if (response.status >= 400) {
            snprintf(m.io.message, sizeof(m.io.message),
                     "The server refused the download (%ld).", response.status);
        } else {
            snprintf(m.io.message, sizeof(m.io.message),
                     "The download stopped: %s. Try again to carry on.",
                     response.error[0] ? response.error : "connection lost");
        }
    }
    Net_FreeResponse(&response);
    free(url);

    if (m.io.ok) {
        SDL_AtomicSet(&m.unpacking, 1);
        Task_SetProgress(0, 1000);
        INSTALL_ERROR error = { { 0 } };
        char *dirs = NULL;
        m.io.ok = Install_Archive(zip_path, m.root, on_unpack_progress, &dirs, &error)
            && (m.io.package.mod[0] == '\0'
                || Levels_SaveInstalled(m.data_dir, &m.io.package, game->name, m.io.level_id,
                                        m.io.level_summary))
            && Install_MarkInstalled(m.data_dir, game->id, dirs);
        free(dirs);
        if (m.io.ok) {
            unlink(zip_path);
            // A custom level added here is listed in the cloud, for other devices.
            if (m.io.package.mod[0] != '\0' && m.io.signed_in) {
                Levels_PutCloud(m.data_dir, m.io.package.mod, true);
            }
        } else {
            snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
        }
    }
    free(zip_path);
    return 0;
}

static int job_prepare(void *const unused)
{
    (void)unused;
    // The cloud's latest saves come down first; without a connection the game
    // plays with what this device has, and they meet at the next sync.
    if (m.io.signed_in) {
        m.io.synced = Cloud_Sync(m.data_dir, &m.io.sync);
    }
    INSTALL_ERROR error = { { 0 } };
    m.io.ok = Install_MirrorTrx(m.trx_dir, m.root, &error);
    snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
    Stats_Flush();
    return 0;
}

static int job_uninstall(void *const unused)
{
    (void)unused;
    m.io.ok = Install_Uninstall(m.data_dir, m.io.game.id, m.io.game.mod);
    return 0;
}

static int job_levels(void *const unused)
{
    (void)unused;
    API_ERROR error = { { 0 } };
    m.io.ok = Levels_FetchPage(m.io.levels_game, m.io.levels_page, m.io.levels_sort,
                               m.io.levels_search, &m.io.levels, &error);
    snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
    return 0;
}

static int job_details(void *const unused)
{
    (void)unused;
    API_ERROR error = { { 0 } };
    m.io.ok = Levels_FetchDetails(m.io.level_id, &m.io.details, &error);
    snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
    return 0;
}

static int job_picture(void *const unused)
{
    (void)unused;
    // At most what the level page shows, at this screen's size.
    m.io.ok = Levels_FetchPicture(m.io.picture_path, 640, 480, &m.io.picture);
    return 0;
}

static int job_package(void *const unused)
{
    (void)unused;
    API_ERROR error = { { 0 } };
    m.io.ok = Levels_RequestPackage(m.io.level_id, m.io.level_mod, m.io.level_title, &m.io.package, &error);
    snprintf(m.io.message, sizeof(m.io.message), "%s", error.message);
    return 0;
}

static void clear_io(void)
{
    free(m.io.level_mod);
    free(m.io.level_title);
    free(m.io.level_summary);
    free(m.io.levels_search);
    free(m.io.picture_path);
    Levels_FreeList(&m.io.levels);
    Levels_FreeDetails(&m.io.details);
    Levels_FreePicture(&m.io.picture);
    free(m.io.state);
    free(m.io.catalog_json);
    free(m.io.account);
    free(m.io.url);
    free(m.io.token);
    free(m.io.game.id);
    free(m.io.game.mod);
    free(m.io.game.name);
    free(m.io.game.url);
    memset(&m.io, 0, sizeof(m.io));
}

static bool start_job(const JOB job, const TASK_FUNC func)
{
    if (!Task_Start("nexus-job", func, NULL)) {
        return false;
    }
    m.job = job;
    return true;
}

static void start_refresh(void)
{
    clear_io();
    start_job(JOB_REFRESH, job_refresh);
}

static void start_pairing(void)
{
    free(m.pair_url);
    free(m.pair_state);
    m.pair_url = NULL;
    m.pair_state = NULL;
    m.qr_ok = false;
    m.screen = SCREEN_PAIR;
    clear_io();
    start_job(JOB_PAIR_START, job_pair_start);
}

static GAME copy_game(const GAME *const game)
{
    return (GAME) {
        .id = xstrdup(game->id),
        .mod = xstrdup(game->mod),
        .name = xstrdup(game->name),
        .url = xstrdup(game->url),
        .engine = game->engine,
        .size = game->size,
        .free = game->free,
        .unlocked = game->unlocked,
    };
}

static void start_download(const GAME *const game)
{
    clear_io();
    m.io.game = copy_game(game);
    free(m.download_name);
    m.download_name = xstrdup(game->name);
    SDL_AtomicSet(&m.unpacking, 0);
    m.screen = SCREEN_DOWNLOAD;
    start_job(JOB_DOWNLOAD, job_download);
}

// A new profile's name: the game's, numbered after the first.
static char *new_profile_name(const GAME *const game, const int existing)
{
    return existing == 0 ? xstrdup(game->name) : xasprintf("%s %d", game->name, existing + 1);
}

// Plays a game with a profile: the one given, else the one played last, else
// a new one, as the web app does.
static void start_play(const GAME *const game, const char *const profile_id)
{
    char *id = profile_id ? xstrdup(profile_id) : NULL;
    if (id == NULL) {
        PROFILE_LIST list = Cloud_ListProfiles(m.data_dir, game->mod);
        if (list.count > 0) {
            id = xstrdup(list.items[0].id);
        } else {
            char *const name = new_profile_name(game, 0);
            id = Cloud_CreateProfile(m.data_dir, game, name);
            free(name);
        }
        Cloud_FreeProfiles(&list);
    }
    if (id == NULL || !Cloud_MarkPlayed(m.data_dir, id)) {
        set_status(true, "Could not keep a profile for %s on the card.", game->name);
        free(id);
        return;
    }
    clear_io();
    m.io.signed_in = m.account != NULL;
    free(m.play_mod);
    free(m.play_saves);
    free(m.play_settings);
    m.play_mod = xstrdup(game->mod);
    m.play_saves = Cloud_SavesDir(m.data_dir, id, game->mod);
    m.play_settings = Cloud_SettingsDir(m.data_dir, id, game->mod);
    m.play_engine = game->engine;
    m.play_level = 0;
    for (int i = 0; i < m.mine.count; i++) {
        if (strcmp(m.mine.items[i].mod, game->mod) == 0) {
            m.play_level = m.mine.items[i].level_id;
        }
    }
    free(id);
    set_status(false, m.io.signed_in ? "Fetching your saves..." : "Getting %s ready...", game->name);
    start_job(JOB_PREPARE, job_prepare);
}

static void free_game(GAME *const game)
{
    free(game->id);
    free(game->mod);
    free(game->name);
    free(game->url);
    memset(game, 0, sizeof(*game));
}

// Asks before a game's files are taken off the card.
static void open_uninstall(const GAME *const game)
{
    free_game(&m.uninstall_game);
    m.uninstall_game = copy_game(game);
    m.uninstall_size = Install_UninstallSize(m.data_dir, game->id, game->mod);
    m.uninstall_back = m.screen;
    m.screen = SCREEN_UNINSTALL;
}

static void open_profiles(const GAME *const game)
{
    Cloud_FreeProfiles(&m.profiles);
    m.profiles = Cloud_ListProfiles(m.data_dir, game->mod);
    m.profile_selected = 0;
    free_game(&m.profiles_game);
    m.profiles_game = copy_game(game);
    m.profiles_back = m.screen;
    m.screen = SCREEN_PROFILES;
}

// The game's profiles again, keeping the one selected where it can.
static void reload_profiles(const char *const keep_id)
{
    if (m.profiles_game.mod == NULL) {
        return;
    }
    char *const keep = keep_id ? xstrdup(keep_id) : NULL;
    const int previous = m.profile_selected;
    Cloud_FreeProfiles(&m.profiles);
    m.profiles = Cloud_ListProfiles(m.data_dir, m.profiles_game.mod);
    // The rows are the profiles, then New profile.
    m.profile_selected = previous <= m.profiles.count ? previous : m.profiles.count;
    for (int i = 0; keep && i < m.profiles.count; i++) {
        if (strcmp(m.profiles.items[i].id, keep) == 0) {
            m.profile_selected = i;
        }
    }
    free(keep);
}

// Takes a change to the profiles to the cloud now, when signed in.
static void sync_soon(void)
{
    if (m.account != NULL && !Task_IsRunning()) {
        start_refresh();
    }
}

static GAME *profiles_game(void)
{
    return m.profiles_game.mod ? &m.profiles_game : NULL;
}

// ------------------------------------------------------------ levels

static void load_mine(void)
{
    Levels_FreeMine(&m.mine);
    m.mine = Levels_ListMine(m.data_dir);
    if (m.mine_selected >= m.mine.count) {
        m.mine_selected = m.mine.count > 0 ? m.mine.count - 1 : 0;
    }
}

// The installed or cloud-listed level for a TRCustoms level, if any.
static MY_LEVEL *mine_for(const int level_id)
{
    for (int i = 0; i < m.mine.count; i++) {
        if (level_id != 0 && m.mine.items[i].level_id == level_id) {
            return &m.mine.items[i];
        }
    }
    return NULL;
}

static void browse_reset(void)
{
    Levels_FreeList(&m.browse);
    m.browse_selected = 0;
    m.browse_loaded = false;
    m.browse_generation++;
}

// Fetches the next page of the browsed levels, when there is one.
static void browse_fetch(void)
{
    if (Task_IsRunning() || (m.browse_loaded && m.browse.page >= m.browse.pages)) {
        return;
    }
    clear_io();
    m.io.levels_game = m.browse_game;
    m.io.levels_page = m.browse_loaded ? m.browse.page + 1 : 1;
    m.io.levels_sort = m.browse_sort;
    m.io.levels_search = xstrdup(m.search);
    m.io.generation = m.browse_generation;
    start_job(JOB_LEVELS, job_levels);
}

static void set_picture(GFX_IMAGE **const slot, char **const slot_path, const char *const path,
                        const PICTURE *const picture)
{
    Gfx_FreeImage(*slot);
    *slot = picture && picture->rgba ? Gfx_CreateImage(picture->rgba, picture->width, picture->height) : NULL;
    free(*slot_path);
    *slot_path = path ? xstrdup(path) : NULL;
}

static const char *level_picture_path(void)
{
    if (m.picture_index == 0 || !m.details_loaded) {
        return m.level.cover;
    }
    const int shot = m.picture_index - 1;
    return shot < m.details.screenshot_count ? m.details.screenshots[shot] : m.level.cover;
}

static void open_level(const LEVEL *const level, const char *const mod, const SCREEN back)
{
    Levels_Free(&m.level);
    m.level = Levels_Copy(level);
    Levels_FreeDetails(&m.details);
    m.details_loaded = false;
    free(m.level_mod);
    m.level_mod = mod ? xstrdup(mod) : NULL;
    m.level_back = back;
    m.picture_index = 0;
    m.scroll = 0;
    set_picture(&m.picture, &m.picture_path, NULL, NULL);
    m.screen = SCREEN_LEVEL;
    if (m.level.id != 0 && !Task_IsRunning()) {
        clear_io();
        m.io.level_id = m.level.id;
        start_job(JOB_DETAILS, job_details);
    }
}

// Asks the server for a level's package, again until it is ready.
static void request_package(void)
{
    clear_io();
    m.io.level_id = m.convert_level.id;
    m.io.level_mod = m.convert_mod ? xstrdup(m.convert_mod) : NULL;
    m.io.level_title = m.convert_mod ? xstrdup(m.convert_level.name) : NULL;
    start_job(JOB_PACKAGE, job_package);
}

static void start_convert(const LEVEL *const level, const char *const mod)
{
    if (Task_IsRunning()) {
        return;
    }
    Levels_Free(&m.convert_level);
    m.convert_level = Levels_Copy(level);
    free(m.convert_mod);
    m.convert_mod = mod ? xstrdup(mod) : NULL;
    memset(&m.convert, 0, sizeof(m.convert));
    m.convert.state = PACKAGE_QUEUED;
    m.convert_back = m.screen;
    m.screen = SCREEN_CONVERT;
    request_package();
}

static void start_level_download(const PACKAGE_STATUS *const package)
{
    clear_io();
    m.io.game = (GAME) {
        .id = xstrdup(package->mod),
        .mod = xstrdup(package->mod),
        .name = xstrdup(m.convert_level.name),
        .url = xstrdup(package->url),
        .engine = package->engine,
        .size = package->size,
        .free = true,
        .unlocked = true,
    };
    m.io.package = *package;
    m.io.level_id = m.convert_level.id;
    m.io.level_summary = m.convert_level.json ? xstrdup(m.convert_level.json) : NULL;
    m.io.signed_in = m.account != NULL;
    free(m.download_name);
    m.download_name = xstrdup(m.convert_level.name);
    SDL_AtomicSet(&m.unpacking, 0);
    m.screen = SCREEN_DOWNLOAD;
    start_job(JOB_DOWNLOAD, job_download);
}

// Plays an installed level, or fetches it.
static void play_or_fetch(const MY_LEVEL *const mine, const LEVEL *const level)
{
    if (mine != NULL && mine->installed) {
        GAME game = Levels_AsGame(mine);
        start_play(&game, NULL);
        free_game(&game);
    } else if (!m.online) {
        set_status(true, "Downloading needs a connection.");
    } else if (level->id == 0) {
        set_status(true, "This level did not come from TRCustoms; add it on the device it came from.");
    } else if (level->unplayable) {
        set_status(true, "%s", level->unplayable);
    } else {
        start_convert(level, mine ? mine->mod : NULL);
    }
}

// A job ended: act on what it brought back.
static void finish_job(void)
{
    const JOB job = m.job;
    m.job = JOB_NONE;
    switch (job) {
    case JOB_REFRESH:
        m.refreshed = true;
        m.online = m.io.ok;
        if (m.io.ok) {
            free(m.account);
            m.account = m.io.account;
            m.io.account = NULL;
            use_catalog(m.io.catalog_json);
            char *const path = data_path("catalog.json");
            write_file_atomic(path, m.io.catalog_json, strlen(m.io.catalog_json));
            free(path);
            if (m.account != NULL && !m.io.synced) {
                set_status(true, "Saves did not sync: %s", m.io.sync.message);
            }
            load_mine();
            if (m.screen == SCREEN_PROFILES && m.profile_selected < m.profiles.count) {
                char *const id = xstrdup(m.profiles.items[m.profile_selected].id);
                reload_profiles(id);
                free(id);
            } else if (m.screen == SCREEN_PROFILES) {
                reload_profiles(NULL);
            }
        } else {
            set_status(true, "Offline: %s", m.io.message);
        }
        break;

    case JOB_PAIR_START:
        if (m.screen != SCREEN_PAIR) {
            break;
        }
        if (!m.io.ok) {
            m.screen = SCREEN_HOME;
            set_status(true, "%s", m.io.message);
            break;
        }
        m.pair_url = m.io.url;
        m.pair_state = m.io.state;
        m.io.url = NULL;
        m.io.state = NULL;
        {
            uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
            m.qr_ok = qrcodegen_encodeText(
                m.pair_url, temp, m.qr, qrcodegen_Ecc_LOW,
                qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX,
                qrcodegen_Mask_AUTO, true);
        }
        m.next_poll = SDL_GetTicks() + POLL_EVERY_MS;
        break;

    case JOB_PAIR_POLL:
        if (m.screen != SCREEN_PAIR) {
            break;
        }
        if (m.io.pair == PAIR_DONE) {
            save_session(m.io.token);
            m.screen = SCREEN_HOME;
            set_status(false, "Signed in as %s.", m.io.account ? m.io.account : "you");
            start_refresh();
            return;
        }
        if (m.io.pair == PAIR_FAILED) {
            m.screen = SCREEN_HOME;
            set_status(true, "%s", m.io.message);
            break;
        }
        m.next_poll = SDL_GetTicks() + POLL_EVERY_MS;
        break;

    case JOB_DOWNLOAD:
        m.screen = SCREEN_HOME;
        if (m.io.ok) {
            set_status(false, "%s is ready to play.", m.io.game.name);
            if (m.io.package.mod[0] != '\0') {
                Stats_InstallLevel(m.io.level_id);
            } else {
                Stats_InstallGame(m.io.game.mod);
            }
        } else {
            set_status(!Task_IsCancelled(), "%s", m.io.message);
        }
        if (m.io.package.mod[0] != '\0') {
            load_mine();
            m.tab = TAB_MINE;
            for (int i = 0; i < m.mine.count; i++) {
                if (strcmp(m.mine.items[i].mod, m.io.package.mod) == 0) {
                    m.mine_selected = i;
                }
            }
        }
        break;

    case JOB_LEVELS:
        if (m.io.generation != m.browse_generation) {
            break; // The filter changed meanwhile.
        }
        if (!m.io.ok) {
            set_status(true, "TRCustoms: %s", m.io.message);
            m.browse_loaded = true;
            m.browse.page = m.browse.pages = 0;
            break;
        }
        {
            LEVEL_LIST *const page = &m.io.levels;
            m.browse.items = xrealloc(m.browse.items, sizeof(LEVEL) * (size_t)(m.browse.count + page->count + 1));
            memcpy(m.browse.items + m.browse.count, page->items, sizeof(LEVEL) * (size_t)page->count);
            m.browse.count += page->count;
            m.browse.page = page->page;
            m.browse.pages = page->pages;
            m.browse.total = page->total;
            free(page->items);
            memset(page, 0, sizeof(*page));
            m.browse_loaded = true;
        }
        break;

    case JOB_DETAILS:
        if (m.screen == SCREEN_LEVEL && m.io.ok && m.io.level_id == m.level.id) {
            Levels_FreeDetails(&m.details);
            m.details = m.io.details;
            memset(&m.io.details, 0, sizeof(m.io.details));
            m.details_loaded = true;
        }
        break;

    case JOB_PICTURE:
        if (m.screen == SCREEN_LEVEL) {
            const char *const wanted = level_picture_path();
            if (wanted && strcmp(wanted, m.io.picture_path) == 0) {
                set_picture(&m.picture, &m.picture_path, m.io.picture_path, &m.io.picture);
            }
        } else if (m.tab == TAB_BROWSE || m.tab == TAB_MINE) {
            set_picture(&m.preview, &m.preview_path, m.io.picture_path, &m.io.picture);
        }
        break;

    case JOB_PACKAGE:
        if (m.screen != SCREEN_CONVERT) {
            break;
        }
        if (!m.io.ok) {
            m.screen = m.convert_back;
            set_status(true, "%s", m.io.message);
            break;
        }
        m.convert = m.io.package;
        if (m.convert.state == PACKAGE_READY) {
            const PACKAGE_STATUS package = m.convert;
            start_level_download(&package);
            return;
        }
        if (m.convert.state == PACKAGE_UNPLAYABLE || m.convert.state == PACKAGE_FAILED) {
            m.screen = m.convert_back;
            set_status(true, "%s", m.convert.message);
            break;
        }
        m.next_convert_poll = SDL_GetTicks() + 3000;
        break;

    case JOB_PREPARE:
        if (!m.io.ok) {
            set_status(true, "%s", m.io.message);
            break;
        }
        if (m.io.signed_in && !m.io.synced) {
            log_error("Playing without syncing: %s", m.io.sync.message);
        }
        // Settings can be how a level is meant to play, so not without them.
        if (!Settings_HandOver(m.data_dir, m.root, m.play_settings, m.play_mod, m.play_engine)) {
            set_status(true, "Could not write the game's settings; is the card full?");
            break;
        }
        {
            char *const next = xasprintf("%s\n%s\n", m.play_mod, m.play_saves);
            const bool written = write_file_atomic(m.out_path, next, strlen(next));
            free(next);
            if (!written) {
                set_status(true, "Could not hand the game over to TRX.");
                break;
            }
        }
        Stats_StartPlay(m.play_mod, m.play_level);
        m.exit_code = EXIT_PLAY;
        m.quit = true;
        break;

    case JOB_UNINSTALL:
        m.screen = m.uninstall_back;
        if (m.io.ok) {
            set_status(false, "Uninstalled %s. Your saves are kept.", m.io.game.name);
        } else {
            set_status(true, "Some files of %s could not be removed from the card.", m.io.game.name);
        }
        load_mine();
        if (m.account != NULL) {
            // The cloud's levels again: one added here since is among them.
            start_refresh();
            return;
        }
        break;

    case JOB_NONE:
        break;
    }
    clear_io();
}

// ---------------------------------------------------------------- actions

static void games_action(const ACTION action)
{
    GAME *const game = selected_game();
    switch (action) {
    case ACTION_UP:
        if (m.catalog.count > 0) {
            m.selected = (m.selected + m.catalog.count - 1) % m.catalog.count;
        }
        break;
    case ACTION_DOWN:
        if (m.catalog.count > 0) {
            m.selected = (m.selected + 1) % m.catalog.count;
        }
        break;
    case ACTION_CONFIRM:
        if (game == NULL || Task_IsRunning()) {
            break;
        }
        if (Install_IsInstalled(m.data_dir, game->id)) {
            start_play(game, NULL);
        } else if (!m.online) {
            set_status(true, "Downloading needs a connection.");
        } else if (game->unlocked) {
            start_download(game);
        } else if (m.account == NULL) {
            start_pairing();
        } else {
            set_status(true, "Your Steam account does not own %s.", game->name);
        }
        break;
    case ACTION_ACCOUNT:
        if (Task_IsRunning()) {
            break;
        }
        if (m.account != NULL) {
            save_session(NULL);
            free(m.account);
            m.account = NULL;
            set_status(false, "Signed out.");
            start_refresh();
        } else if (m.online) {
            start_pairing();
        } else {
            set_status(true, "Signing in needs a connection.");
        }
        break;
    case ACTION_OTHER:
        if (Task_IsRunning()) {
            break;
        }
        if (game != NULL && Install_IsInstalled(m.data_dir, game->id)) {
            open_profiles(game);
        } else {
            start_refresh();
        }
        break;
    case ACTION_START:
        if (game != NULL && Install_IsInstalled(m.data_dir, game->id) && !Task_IsRunning()) {
            open_uninstall(game);
        }
        break;
    case ACTION_BACK:
    case ACTION_QUIT:
        m.exit_code = EXIT_QUIT;
        m.quit = true;
        break;
    default:
        break;
    }
}

static void mine_action(const ACTION action)
{
    MY_LEVEL *const level = m.mine.count > 0 ? &m.mine.items[m.mine_selected] : NULL;
    switch (action) {
    case ACTION_UP:
        if (m.mine.count > 0) {
            m.mine_selected = (m.mine_selected + m.mine.count - 1) % m.mine.count;
            m.selection_moved = SDL_GetTicks();
        }
        break;
    case ACTION_DOWN:
        if (m.mine.count > 0) {
            m.mine_selected = (m.mine_selected + 1) % m.mine.count;
            m.selection_moved = SDL_GetTicks();
        }
        break;
    case ACTION_CONFIRM:
        if (level != NULL && !Task_IsRunning()) {
            LEVEL summary = Levels_Copy(&level->summary);
            if (summary.id == 0) {
                summary.id = level->level_id;
            }
            if (summary.name == NULL) {
                summary.name = xstrdup(level->name);
            }
            play_or_fetch(level, &summary);
            Levels_Free(&summary);
        }
        break;
    case ACTION_OTHER:
        if (level != NULL && level->installed && !Task_IsRunning()) {
            GAME game = Levels_AsGame(level);
            open_profiles(&game);
            free_game(&game);
        }
        break;
    case ACTION_ACCOUNT:
        if (level != NULL && level->summary.name != NULL && !Task_IsRunning()) {
            open_level(&level->summary, level->mod, SCREEN_HOME);
        }
        break;
    case ACTION_START:
        if (level != NULL && level->installed && !Task_IsRunning()) {
            GAME game = Levels_AsGame(level);
            open_uninstall(&game);
            free_game(&game);
        }
        break;
    case ACTION_BACK:
        m.tab = TAB_GAMES;
        break;
    default:
        break;
    }
}

static void browse_action(const ACTION action)
{
    switch (action) {
    case ACTION_UP:
        if (m.browse.count > 0) {
            m.browse_selected = (m.browse_selected + m.browse.count - 1) % m.browse.count;
            m.selection_moved = SDL_GetTicks();
        }
        break;
    case ACTION_DOWN:
        if (m.browse.count > 0) {
            m.browse_selected = (m.browse_selected + 1) % m.browse.count;
            m.selection_moved = SDL_GetTicks();
        }
        break;
    case ACTION_LEFT:
        m.browse_game = m.browse_game == 1 ? 3 : m.browse_game - 1;
        browse_reset();
        break;
    case ACTION_RIGHT:
        m.browse_game = m.browse_game % 3 + 1;
        browse_reset();
        break;
    case ACTION_OTHER:
        m.browse_sort = (LEVEL_SORT)((m.browse_sort + 1) % SORT_COUNT);
        browse_reset();
        break;
    case ACTION_START:
        snprintf(m.typed, sizeof(m.typed), "%s", m.search);
        m.naming = false;
        m.key_row = 0;
        m.key_col = 0;
        m.screen = SCREEN_KEYBOARD;
        break;
    case ACTION_CONFIRM:
        if (m.browse.count > 0 && !Task_IsRunning()) {
            const LEVEL *const level = &m.browse.items[m.browse_selected];
            const MY_LEVEL *const mine = mine_for(level->id);
            open_level(level, mine ? mine->mod : NULL, SCREEN_HOME);
        }
        break;
    case ACTION_BACK:
        if (m.search[0] != '\0') {
            m.search[0] = '\0';
            browse_reset();
        } else {
            m.tab = TAB_GAMES;
        }
        break;
    default:
        break;
    }
}

static void home_action(const ACTION action)
{
    if (action == ACTION_TAB_LEFT || action == ACTION_TAB_RIGHT) {
        m.tab = (TAB)((m.tab + (action == ACTION_TAB_LEFT ? TAB_COUNT - 1 : 1)) % TAB_COUNT);
        m.selection_moved = SDL_GetTicks();
        if (m.tab == TAB_MINE) {
            load_mine();
        }
        return;
    }
    switch (m.tab) {
    case TAB_GAMES:
        games_action(action);
        break;
    case TAB_MINE:
        mine_action(action);
        break;
    case TAB_BROWSE:
        browse_action(action);
        break;
    case TAB_COUNT:
        break;
    }
}

static void level_action(const ACTION action)
{
    const int pictures = 1 + (m.details_loaded ? m.details.screenshot_count : 0);
    switch (action) {
    case ACTION_UP:
        m.scroll = m.scroll > 0 ? m.scroll - Gfx_Px(40) : 0;
        if (m.scroll < 0) {
            m.scroll = 0;
        }
        break;
    case ACTION_DOWN:
        m.scroll += Gfx_Px(40);
        break;
    case ACTION_LEFT:
        m.picture_index = (m.picture_index + pictures - 1) % pictures;
        break;
    case ACTION_RIGHT:
        m.picture_index = (m.picture_index + 1) % pictures;
        break;
    case ACTION_CONFIRM:
        if (!Task_IsRunning()) {
            const MY_LEVEL *mine = mine_for(m.level.id);
            if (mine == NULL && m.level_mod != NULL) {
                for (int i = 0; i < m.mine.count; i++) {
                    if (strcmp(m.mine.items[i].mod, m.level_mod) == 0) {
                        mine = &m.mine.items[i];
                    }
                }
            }
            play_or_fetch(mine, &m.level);
        }
        break;
    case ACTION_OTHER: {
        const MY_LEVEL *const mine = mine_for(m.level.id);
        if (mine != NULL && mine->installed && !Task_IsRunning()) {
            GAME game = Levels_AsGame(mine);
            open_profiles(&game);
            free_game(&game);
        }
        break;
    }
    case ACTION_START: {
        const MY_LEVEL *const mine = mine_for(m.level.id);
        if (mine != NULL && mine->installed && !Task_IsRunning()) {
            GAME game = Levels_AsGame(mine);
            open_uninstall(&game);
            free_game(&game);
        }
        break;
    }
    case ACTION_BACK:
        m.screen = m.level_back;
        break;
    default:
        break;
    }
}

// The search keyboard's keys, row by row; the last row's are actions.
static const char *const KEY_ROWS[] = { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ0123", "456789-':!" };
#define KEY_ROW_COUNT 4
#define KEY_COLS 10

// How long what is typed may be: a search, or a profile's name as the cloud
// keeps it.
static size_t typed_limit(void)
{
    return m.naming ? 120 : 47;
}

// Takes off the last character typed, all of its bytes.
static void delete_typed(void)
{
    size_t length = strlen(m.typed);
    while (length > 0 && ((unsigned char)m.typed[length - 1] & 0xC0) == 0x80) {
        length--;
    }
    if (length > 0) {
        length--;
    }
    m.typed[length] = '\0';
}

// What is typed, without spaces around it.
static void trim_typed(void)
{
    size_t end = strlen(m.typed);
    while (end > 0 && m.typed[end - 1] == ' ') {
        m.typed[--end] = '\0';
    }
    size_t start = 0;
    while (m.typed[start] == ' ') {
        start++;
    }
    memmove(m.typed, m.typed + start, strlen(m.typed + start) + 1);
}

static void sync_soon(void);
static void reload_profiles(const char *keep_id);

static void keyboard_done(void)
{
    trim_typed();
    if (!m.naming) {
        snprintf(m.search, sizeof(m.search), "%s", m.typed);
        browse_reset();
        m.screen = SCREEN_HOME;
        return;
    }
    if (m.typed[0] == '\0') {
        set_status(true, "A profile needs a name.");
        return;
    }
    if (Task_IsRunning()) {
        set_status(false, "One moment: the launcher is busy.");
        return;
    }
    if (!Cloud_RenameProfile(m.data_dir, m.rename_id, m.typed)) {
        set_status(true, "Could not rename the profile on the card.");
        return;
    }
    reload_profiles(m.rename_id);
    m.screen = SCREEN_PROFILES;
    sync_soon();
}

static void keyboard_action(const ACTION action)
{
    const size_t length = strlen(m.typed);
    switch (action) {
    case ACTION_UP:
        m.key_row = (m.key_row + KEY_ROW_COUNT - 1) % KEY_ROW_COUNT;
        break;
    case ACTION_DOWN:
        m.key_row = (m.key_row + 1) % KEY_ROW_COUNT;
        break;
    case ACTION_LEFT:
        m.key_col = (m.key_col + KEY_COLS - 1) % KEY_COLS;
        break;
    case ACTION_RIGHT:
        m.key_col = (m.key_col + 1) % KEY_COLS;
        break;
    case ACTION_CONFIRM:
        if (length < typed_limit() && length + 1 < sizeof(m.typed)) {
            const char key = KEY_ROWS[m.key_row][m.key_col];
            const bool lower = !(m.naming && m.capitals);
            m.typed[length] = (char)(lower && key >= 'A' && key <= 'Z' ? key - 'A' + 'a' : key);
            m.typed[length + 1] = '\0';
        }
        break;
    case ACTION_ACCOUNT:
        if (length > 0 && length < typed_limit() && length + 1 < sizeof(m.typed) && m.typed[length - 1] != ' ') {
            m.typed[length] = ' ';
            m.typed[length + 1] = '\0';
        }
        break;
    case ACTION_TAB_LEFT:
    case ACTION_TAB_RIGHT:
        if (m.naming) {
            m.capitals = !m.capitals;
        }
        break;
    case ACTION_BACK:
        if (length > 0) {
            delete_typed();
        } else {
            m.screen = m.naming ? SCREEN_PROFILES : SCREEN_HOME;
        }
        break;
    case ACTION_START:
    case ACTION_OTHER:
        keyboard_done();
        break;
    default:
        break;
    }
}

// The game's profiles, then a row to start a new one.
static void profiles_action(const ACTION action)
{
    const int rows = m.profiles.count + 1;
    GAME *const game = profiles_game();
    switch (action) {
    case ACTION_UP:
        m.profile_selected = (m.profile_selected + rows - 1) % rows;
        break;
    case ACTION_DOWN:
        m.profile_selected = (m.profile_selected + 1) % rows;
        break;
    case ACTION_CONFIRM:
        if (game == NULL || Task_IsRunning()) {
            break;
        }
        if (m.profile_selected < m.profiles.count) {
            start_play(game, m.profiles.items[m.profile_selected].id);
        } else {
            char *const name = new_profile_name(game, m.profiles.count);
            char *const id = Cloud_CreateProfile(m.data_dir, game, name);
            free(name);
            if (id == NULL) {
                set_status(true, "Could not make a profile on the card.");
                break;
            }
            start_play(game, id);
            free(id);
        }
        break;
    case ACTION_OTHER:
        if (m.profile_selected < m.profiles.count) {
            if (Task_IsRunning()) {
                set_status(false, "One moment: the launcher is busy.");
                break;
            }
            const PROFILE_ITEM *const item = &m.profiles.items[m.profile_selected];
            free(m.rename_id);
            m.rename_id = xstrdup(item->id);
            // As much of the name as fits, whole characters only.
            snprintf(m.typed, sizeof(m.typed), "%s", item->name);
            if (strlen(item->name) >= sizeof(m.typed)) {
                size_t end = sizeof(m.typed) - 1;
                while (end > 0 && ((unsigned char)m.typed[end] & 0xC0) == 0x80) {
                    end--;
                }
                m.typed[end] = '\0';
            }
            m.naming = true;
            m.capitals = false;
            m.key_row = 0;
            m.key_col = 0;
            m.screen = SCREEN_KEYBOARD;
        }
        break;
    case ACTION_ACCOUNT:
        if (m.profile_selected < m.profiles.count) {
            if (Task_IsRunning()) {
                set_status(false, "One moment: the launcher is busy.");
                break;
            }
            m.screen = SCREEN_DELETE_PROFILE;
        }
        break;
    case ACTION_BACK:
        if (!Task_IsRunning()) {
            m.screen = m.profiles_back;
        }
        break;
    default:
        break;
    }
}

// Asking before a profile is deleted, saves and all.
static void delete_profile_action(const ACTION action)
{
    if (action == ACTION_BACK) {
        m.screen = SCREEN_PROFILES;
        return;
    }
    if (action != ACTION_CONFIRM || m.profile_selected >= m.profiles.count) {
        return;
    }
    if (Task_IsRunning()) {
        set_status(false, "One moment: the launcher is busy.");
        return;
    }
    const PROFILE_ITEM *const item = &m.profiles.items[m.profile_selected];
    char *const name = xstrdup(item->name);
    if (Cloud_DeleteProfile(m.data_dir, item->id)) {
        set_status(false, "Deleted %s.", name);
        reload_profiles(NULL);
        sync_soon();
    } else {
        set_status(true, "Could not delete the profile from the card.");
    }
    free(name);
    m.screen = SCREEN_PROFILES;
}

static void uninstall_action(const ACTION action)
{
    if (m.job == JOB_UNINSTALL) {
        return; // It finishes what it began.
    }
    if (action == ACTION_BACK) {
        m.screen = m.uninstall_back;
    } else if (action == ACTION_CONFIRM) {
        if (Task_IsRunning()) {
            set_status(false, "One moment: the launcher is busy.");
            return;
        }
        clear_io();
        m.io.game = copy_game(&m.uninstall_game);
        start_job(JOB_UNINSTALL, job_uninstall);
    }
}

static void handle_action(const ACTION action)
{
    if (action == ACTION_NONE) {
        return;
    }
    if (action == ACTION_QUIT) {
        Task_Cancel();
        m.exit_code = EXIT_QUIT;
        m.quit = true;
        return;
    }
    switch (m.screen) {
    case SCREEN_HOME:
        home_action(action);
        break;
    case SCREEN_PROFILES:
        profiles_action(action);
        break;
    case SCREEN_DELETE_PROFILE:
        delete_profile_action(action);
        break;
    case SCREEN_UNINSTALL:
        uninstall_action(action);
        break;
    case SCREEN_LEVEL:
        level_action(action);
        break;
    case SCREEN_KEYBOARD:
        keyboard_action(action);
        break;
    case SCREEN_CONVERT:
        if (action == ACTION_BACK) {
            // The server carries on; asking again later finds it further along.
            m.screen = m.convert_back;
        }
        break;
    case SCREEN_PAIR:
        if (action == ACTION_BACK) {
            m.screen = SCREEN_HOME;
        }
        break;
    case SCREEN_DOWNLOAD:
        if (action == ACTION_BACK) {
            Task_Cancel();
        }
        break;
    case SCREEN_NO_TRX:
        if (action == ACTION_BACK || action == ACTION_CONFIRM) {
            m.exit_code = EXIT_QUIT;
            m.quit = true;
        }
        break;
    }
}

// -------------------------------------------------------------- drawing

// Prompts along the bottom: a label in a box, then what it does.
// A button as the console wears it: a disc for a face button, a pill for
// the shoulders and Start. Returns its width.
static int draw_button(const int x, const int middle, const ACTION action, const bool quiet)
{
    const char *const label = Input_Label(action);
    const int height = Gfx_Px(24);
    const int size = Gfx_Px(strlen(label) > 1 ? 15 : 18);
    int width = height;
    if (strlen(label) > 1) {
        width = Gfx_TextWidth(size, label) + Gfx_Px(16);
    }
    Gfx_FillRound(x, middle - height / 2, width, height, height / 2, quiet ? COLOR_LINE : COLOR_GOLD);
    Gfx_TextMiddle(x + width / 2, middle, size, quiet ? COLOR_TEXT : COLOR_BACKGROUND, ALIGN_CENTER, label);
    return width;
}

static int button_width(const ACTION action)
{
    const char *const label = Input_Label(action);
    return strlen(label) > 1 ? Gfx_TextWidth(Gfx_Px(15), label) + Gfx_Px(16) : Gfx_Px(24);
}

static void draw_prompts(const ACTION *const actions, const char *const *const texts, const int count)
{
    const int size = Gfx_Px(19);
    const int middle = Gfx_Height() - Gfx_Px(25);
    Gfx_FillRect(0, Gfx_Height() - Gfx_Px(50), Gfx_Width(), Gfx_Px(1), COLOR_LINE);
    int x = Gfx_Width() - Gfx_Px(20);
    for (int i = count - 1; i >= 0; i--) {
        x -= Gfx_TextWidth(size, texts[i]);
        Gfx_TextMiddle(x, middle, size, COLOR_TEXT, ALIGN_LEFT, texts[i]);
        x -= Gfx_Px(8) + button_width(actions[i]);
        draw_button(x, middle, actions[i], false);
        x -= Gfx_Px(22);
    }
}

static void draw_header(void)
{
    const int margin = Gfx_Px(20);
    const int middle = Gfx_Px(30);
    if (m_LogoMark != NULL && m_LogoWord != NULL) {
        const int mark_h = Gfx_Px(Gfx_ImageHeight(m_LogoMark));
        const int mark_w = Gfx_ImageWidth(m_LogoMark) * mark_h / Gfx_ImageHeight(m_LogoMark);
        Gfx_DrawImage(m_LogoMark, margin, middle - mark_h / 2, mark_w, mark_h);
        const int word_h = Gfx_Px(Gfx_ImageHeight(m_LogoWord));
        const int word_w = Gfx_ImageWidth(m_LogoWord) * word_h / Gfx_ImageHeight(m_LogoWord);
        Gfx_DrawImage(m_LogoWord, margin + mark_w + Gfx_Px(10), middle - word_h / 2 + Gfx_Px(1), word_w, word_h);
    } else {
        Gfx_TextMiddle(margin, middle, Gfx_Px(28), COLOR_TEXT, ALIGN_LEFT, "Tombs Nexus");
    }
    const char *who = m.account ? m.account : (m.online ? "Not signed in" : "Offline");
    if (!m.refreshed && m.account == NULL) {
        who = "Connecting...";
    }
    const int size = Gfx_Px(18);
    const int right = Gfx_Width() - margin;
    Gfx_TextMiddle(right, middle, size, m.account ? COLOR_TEXT : COLOR_DIM, ALIGN_RIGHT, who);
    // Online or not, at a glance.
    const int dot = Gfx_Px(8);
    Gfx_FillRound(right - Gfx_TextWidth(size, who) - Gfx_Px(10) - dot, middle - dot / 2, dot, dot, dot / 2,
                  m.online ? COLOR_GOLD : COLOR_LINE);
    Gfx_FillRect(margin, Gfx_Px(56), Gfx_Width() - 2 * margin, Gfx_Px(1), COLOR_LINE);
}

static void draw_status(void)
{
    if (m.status[0] == '\0' || SDL_TICKS_PASSED(SDL_GetTicks(), m.status_until)) {
        return;
    }
    const int margin = Gfx_Px(20);
    Gfx_TextWrapped(
        margin, Gfx_Height() - Gfx_Px(84), Gfx_Width() - 2 * margin,
        Gfx_Px(18), m.status_is_error ? COLOR_ERROR : COLOR_GOLD, m.status);
}

// A list of rows beside the panel: draws rows first..first+visible.
static int list_first(const int selected, const int count, const int visible)
{
    int first = selected - visible / 2;
    if (first > count - visible) {
        first = count - visible;
    }
    return first < 0 ? 0 : first;
}

// Rows of the lists: their height, and the room between them.
#define ROW_H Gfx_Px(36)
#define ROW_PITCH Gfx_Px(41)

static void draw_row(const int x, const int y, const int width, const int height, const bool selected)
{
    Gfx_FillRound(x, y, width, height, Gfx_Px(8), selected ? COLOR_SELECTED : COLOR_PANEL);
    if (selected) {
        Gfx_FillRound(x + Gfx_Px(6), y + Gfx_Px(8), Gfx_Px(4), height - Gfx_Px(16), Gfx_Px(2), COLOR_GOLD);
    }
}

// How many rows fit from top down to the status line.
static int rows_visible(const int top)
{
    return (Gfx_Height() - Gfx_Px(88) - top + (ROW_PITCH - ROW_H)) / ROW_PITCH;
}

// A row's name, cut off before what is on its right.
static void draw_row_text(const int x, const int y, const int width, const char *const name, const COLOR name_color,
                          const char *const right, const COLOR right_color)
{
    const int middle = y + ROW_H / 2;
    const int right_w = right && right[0] ? Gfx_TextWidth(Gfx_Px(16), right) + Gfx_Px(16) : 0;
    Gfx_Clip(x, y, width - right_w - Gfx_Px(8), ROW_H);
    Gfx_TextMiddle(x + Gfx_Px(20), middle, Gfx_Px(21), name_color, ALIGN_LEFT, name);
    Gfx_Unclip();
    if (right_w > 0) {
        Gfx_TextMiddle(x + width - Gfx_Px(14), middle, Gfx_Px(16), right_color, ALIGN_RIGHT, right);
    }
}

static void draw_games(void)
{
    const int margin = Gfx_Px(20);
    const int top = Gfx_Px(104);
    const int width = Gfx_Width() - 2 * margin;

    if (m.catalog.count == 0) {
        Gfx_TextWrapped(
            margin, top, width, Gfx_Px(20), COLOR_DIM,
            m.refreshed ? "The server offers no games right now."
                        : "Asking the server what it offers...");
    }
    const int visible = rows_visible(top);
    const int first = list_first(m.selected, m.catalog.count, visible);
    for (int i = first; i < m.catalog.count && i < first + visible; i++) {
        const GAME *const game = &m.catalog.games[i];
        const int y = top + (i - first) * ROW_PITCH;
        draw_row(margin, y, width, ROW_H, i == m.selected);
        char right[64];
        COLOR right_color = COLOR_DIM;
        if (Install_IsInstalled(m.data_dir, game->id)) {
            snprintf(right, sizeof(right), "Ready");
            right_color = COLOR_GOLD;
        } else if (game->unlocked) {
            format_size(right, sizeof(right), game->size);
        } else {
            snprintf(right, sizeof(right), "Locked");
        }
        draw_row_text(margin, y, width, game->name, COLOR_TEXT, right, right_color);
    }

    // What the selected game needs, above the prompts.
    const GAME *const game = selected_game();
    const char *hint = NULL;
    if (game != NULL && !Install_IsInstalled(m.data_dir, game->id)) {
        if (game->unlocked && game->free) {
            hint = "Free: its publisher gave it away.";
        } else if (!game->unlocked) {
            hint = m.account ? "Your Steam account does not own this game."
                             : "Sign in with a Steam account that owns this game.";
        }
    }
    if (hint != NULL && (m.status[0] == '\0' || SDL_TICKS_PASSED(SDL_GetTicks(), m.status_until))) {
        Gfx_Text(margin, Gfx_Height() - Gfx_Px(84), Gfx_Px(18), COLOR_DIM, ALIGN_LEFT, hint);
    }
    draw_status();

    const char *confirm = "Play";
    if (game != NULL && !Install_IsInstalled(m.data_dir, game->id)) {
        confirm = game->unlocked ? "Download" : (m.account ? "Play" : "Sign in");
    }
    const bool installed = game != NULL && Install_IsInstalled(m.data_dir, game->id);
    if (installed) {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_OTHER, ACTION_START, ACTION_ACCOUNT, ACTION_BACK };
        const char *const texts[] = { confirm, "Profiles", "Uninstall", m.account ? "Sign out" : "Sign in", "Quit" };
        draw_prompts(actions, texts, 5);
    } else {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_ACCOUNT, ACTION_BACK };
        const char *const texts[] = { confirm, m.account ? "Sign out" : "Sign in", "Quit" };
        draw_prompts(actions, texts, 3);
    }
}

// The tabs along the top, L1 and R1 moving between them.
// The tabs along the top, L1 and R1 moving between them.
static void draw_tabs(void)
{
    const int margin = Gfx_Px(20);
    const int middle = Gfx_Px(80);
    const int size = Gfx_Px(21);
    int x = margin;
    x += draw_button(x, middle, ACTION_TAB_LEFT, true) + Gfx_Px(16);
    for (int i = 0; i < TAB_COUNT; i++) {
        const bool current = i == (int)m.tab;
        const int width = Gfx_TextWidth(size, TAB_NAMES[i]);
        Gfx_TextMiddle(x, middle, size, current ? COLOR_TEXT : COLOR_DIM, ALIGN_LEFT, TAB_NAMES[i]);
        if (current) {
            Gfx_FillRound(x, middle + Gfx_Px(13), width, Gfx_Px(3), Gfx_Px(1), COLOR_GOLD);
        }
        x += width + Gfx_Px(24);
    }
    draw_button(x - Gfx_Px(8), middle, ACTION_TAB_RIGHT, true);
}

// A level's facts, one to a line, as far as they go: the height used.
// A level's facts, one to a line, as far as they go: the height used.
static int draw_level_facts(const LEVEL *const level, const int x, const int y, const int width, const int size)
{
    int used = 0;
    char line[160];
    if (level->authors && level->authors[0]) {
        snprintf(line, sizeof(line), "by %s", level->authors);
        used += Gfx_TextWrapped(x, y + used, width, size, COLOR_GOLD, line);
    }
    if (level->difficulty || level->duration) {
        snprintf(line, sizeof(line), "%s%s%s", level->difficulty ? level->difficulty : "",
                 level->difficulty && level->duration ? "  \xc2\xb7  " : "", level->duration ? level->duration : "");
        used += Gfx_TextWrapped(x, y + used, width, size, COLOR_TEXT, line);
    }
    if (level->rating) {
        used += Gfx_TextWrapped(x, y + used, width, size, COLOR_TEXT, level->rating);
    }
    char bytes[32] = "";
    if (level->size > 0) {
        format_size(bytes, sizeof(bytes), level->size);
    }
    snprintf(line, sizeof(line), "%s%s%s", bytes, bytes[0] && level->release ? "  \xc2\xb7  " : "",
             level->release ? level->release : "");
    if (line[0]) {
        used += Gfx_TextWrapped(x, y + used, width, size, COLOR_DIM, line);
    }
    if (level->unplayable) {
        used += Gfx_TextWrapped(x, y + used, width, size, COLOR_ERROR, level->unplayable);
    }
    return used;
}

// The panel beside a list of levels: the selected one's cover and facts.
// A cover in its frame: filling it, corners rounded; dots while it loads.
static void draw_cover(const GFX_IMAGE *const image, const bool loading, const int x, const int y, const int w, const int h)
{
    Gfx_FillRound(x, y, w, h, Gfx_Px(10), COLOR_PANEL);
    if (image != NULL) {
        Gfx_DrawImageCover(image, x, y, w, h);
        Gfx_RoundCorners(x, y, w, h, Gfx_Px(10), COLOR_BACKGROUND);
    } else if (loading) {
        const int dot = Gfx_Px(6);
        const int lit = (int)(SDL_GetTicks() / 300 % 3);
        for (int i = 0; i < 3; i++) {
            Gfx_FillRound(x + w / 2 + (i - 1) * Gfx_Px(14) - dot / 2, y + h / 2 - dot / 2, dot, dot, dot / 2,
                          i == lit ? COLOR_GOLD : COLOR_LINE);
        }
    }
}

// The panel beside a list of levels: the selected one's cover and facts.
static void draw_level_panel(const LEVEL *const level, const int x, const int y, const int width)
{
    if (level == NULL) {
        return;
    }
    const int cover_h = width * 9 / 16;
    const bool shown = m.preview && level->cover && m.preview_path && strcmp(m.preview_path, level->cover) == 0;
    draw_cover(shown ? m.preview : NULL, level->cover != NULL, x, y, width, cover_h);
    draw_level_facts(level, x, y + cover_h + Gfx_Px(10), width, Gfx_Px(17));
}



static void draw_mine(void)
{
    const int margin = Gfx_Px(20);
    const int top = Gfx_Px(104);
    const int panel_w = Gfx_Px(236);
    const int list_w = Gfx_Width() - 2 * margin - panel_w - Gfx_Px(14);
    if (m.mine.count == 0) {
        Gfx_TextWrapped(margin, top, Gfx_Width() - 2 * margin, Gfx_Px(20), COLOR_DIM,
                        "No custom levels yet. Find some in the TRCustoms tab; levels you add on "
                        "tombs.nexus show up here too.");
        return;
    }
    const int visible = rows_visible(top);
    const int first = list_first(m.mine_selected, m.mine.count, visible);
    for (int i = first; i < m.mine.count && i < first + visible; i++) {
        const MY_LEVEL *const level = &m.mine.items[i];
        const int y = top + (i - first) * ROW_PITCH;
        draw_row(margin, y, list_w, ROW_H, i == m.mine_selected);
        draw_row_text(margin, y, list_w, level->name, COLOR_TEXT, level->installed ? "Ready" : "In your cloud",
                      level->installed ? COLOR_GOLD : COLOR_DIM);
    }
    const MY_LEVEL *const selected = &m.mine.items[m.mine_selected];
    if (selected->summary.name) {
        draw_level_panel(&selected->summary, Gfx_Width() - margin - panel_w, top, panel_w);
    }
}

// The filter over TRCustoms' list: the game (left and right), the order (Y)
// and the search (Start).
static void draw_filter(const int x, const int middle, const int list_w)
{
    const int size = Gfx_Px(17);
    const int chip_h = Gfx_Px(26);
    const int arrow = Gfx_Px(6);
    int cx = x;
    Gfx_FillTriangle(cx, middle, cx + arrow + Gfx_Px(2), middle - arrow - Gfx_Px(1), cx + arrow + Gfx_Px(2),
                     middle + arrow + Gfx_Px(1), COLOR_GOLD);
    cx += arrow + Gfx_Px(10);
    for (int game = 1; game <= 3; game++) {
        char name[8];
        snprintf(name, sizeof(name), "TR%d", game);
        const int chip_w = Gfx_TextWidth(size, name) + Gfx_Px(20);
        const bool current = game == m.browse_game;
        Gfx_FillRound(cx, middle - chip_h / 2, chip_w, chip_h, chip_h / 2, current ? COLOR_GOLD : COLOR_PANEL);
        Gfx_TextMiddle(cx + chip_w / 2, middle, size, current ? COLOR_BACKGROUND : COLOR_DIM, ALIGN_CENTER, name);
        cx += chip_w + Gfx_Px(6);
    }
    cx += Gfx_Px(4);
    Gfx_FillTriangle(cx + arrow + Gfx_Px(2), middle, cx, middle - arrow - Gfx_Px(1), cx, middle + arrow + Gfx_Px(1),
                     COLOR_GOLD);
    cx += arrow + Gfx_Px(20);

    cx += draw_button(cx, middle, ACTION_OTHER, true) + Gfx_Px(7);
    cx += Gfx_TextMiddle(cx, middle, size, COLOR_TEXT, ALIGN_LEFT, Levels_SortName(m.browse_sort)) + Gfx_Px(16);

    if (m.search[0]) {
        char quoted[80];
        snprintf(quoted, sizeof(quoted), "\xe2\x80\x9c%s\xe2\x80\x9d", m.search);
        const int chip_w = Gfx_TextWidth(size, quoted) + Gfx_Px(20);
        if (cx + chip_w <= x + list_w) {
            Gfx_FillRound(cx, middle - chip_h / 2, chip_w, chip_h, chip_h / 2, COLOR_PANEL);
            Gfx_TextMiddle(cx + chip_w / 2, middle, size, COLOR_TEXT, ALIGN_CENTER, quoted);
        }
    } else if (m.browse_loaded && m.browse.total > 0) {
        char total[32];
        snprintf(total, sizeof(total), "%d levels", m.browse.total);
        Gfx_TextMiddle(x + list_w, middle, Gfx_Px(16), COLOR_DIM, ALIGN_RIGHT, total);
    }
}

static void draw_browse(void)
{
    const int margin = Gfx_Px(20);
    const int panel_w = Gfx_Px(236);
    const int list_w = Gfx_Width() - 2 * margin - panel_w - Gfx_Px(14);
    draw_filter(margin, Gfx_Px(118), list_w);
    const int top = Gfx_Px(142);

    if (m.browse.count == 0) {
        Gfx_TextWrapped(margin, top, list_w, Gfx_Px(20), COLOR_DIM,
                        !m.browse_loaded ? "Asking TRCustoms..."
                        : m.search[0]    ? "No levels match. Press B to clear the search."
                                         : "TRCustoms lists no levels here.");
        return;
    }
    const int visible = rows_visible(top);
    const int first = list_first(m.browse_selected, m.browse.count, visible);
    for (int i = first; i < m.browse.count && i < first + visible; i++) {
        const LEVEL *const level = &m.browse.items[i];
        const int y = top + (i - first) * ROW_PITCH;
        draw_row(margin, y, list_w, ROW_H, i == m.browse_selected);
        const MY_LEVEL *const mine = mine_for(level->id);
        const char *const state = mine && mine->installed ? "Ready" : level->unplayable ? "Unplayable" : "";
        draw_row_text(margin, y, list_w, level->name, level->unplayable ? COLOR_DIM : COLOR_TEXT, state,
                      level->unplayable ? COLOR_ERROR : COLOR_GOLD);
    }
    if (m.browse.page < m.browse.pages && m.browse_selected >= m.browse.count - 1) {
        Gfx_Text(margin + list_w / 2, top + visible * ROW_PITCH, Gfx_Px(16), COLOR_DIM, ALIGN_CENTER, "Loading more...");
    }
    draw_level_panel(&m.browse.items[m.browse_selected], Gfx_Width() - margin - panel_w, Gfx_Px(104), panel_w);
}

static void draw_home(void)
{
    draw_header();
    draw_tabs();
    switch (m.tab) {
    case TAB_GAMES:
        draw_games();
        return;
    case TAB_MINE: {
        draw_mine();
        draw_status();
        const MY_LEVEL *const level = m.mine.count > 0 ? &m.mine.items[m.mine_selected] : NULL;
        if (level == NULL) {
            const ACTION actions[] = { ACTION_BACK };
            const char *const texts[] = { "Games" };
            draw_prompts(actions, texts, 1);
        } else if (level->installed && level->summary.name) {
            const ACTION actions[] = { ACTION_CONFIRM, ACTION_OTHER, ACTION_START, ACTION_ACCOUNT, ACTION_BACK };
            const char *const texts[] = { "Play", "Profiles", "Uninstall", "About", "Games" };
            draw_prompts(actions, texts, 5);
        } else if (level->installed) {
            const ACTION actions[] = { ACTION_CONFIRM, ACTION_OTHER, ACTION_START, ACTION_BACK };
            const char *const texts[] = { "Play", "Profiles", "Uninstall", "Games" };
            draw_prompts(actions, texts, 4);
        } else {
            const ACTION actions[] = { ACTION_CONFIRM, ACTION_ACCOUNT, ACTION_BACK };
            const char *const texts[] = { "Download", "About", "Games" };
            draw_prompts(actions, texts, 3);
        }
        return;
    }
    case TAB_BROWSE: {
        draw_browse();
        draw_status();
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_OTHER, ACTION_START, ACTION_BACK };
        const char *const texts[] = { "Open", "Sort", "Search", m.search[0] ? "Clear" : "Games" };
        draw_prompts(actions, texts, 4);
        return;
    }
    case TAB_COUNT:
        return;
    }
}

static void draw_level(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    const int top = Gfx_Px(72);
    const int picture_w = Gfx_Px(320);
    const int picture_h = picture_w * 9 / 16;
    const int right = margin + picture_w + Gfx_Px(18);
    const int right_w = Gfx_Width() - right - margin;

    const char *const wanted = level_picture_path();
    const bool shown = m.picture && wanted && m.picture_path && strcmp(wanted, m.picture_path) == 0;
    draw_cover(shown ? m.picture : NULL, wanted != NULL, margin, top, picture_w, picture_h);
    const int pictures = 1 + (m.details_loaded ? m.details.screenshot_count : 0);
    if (pictures > 1) {
        // Arrows on the picture, and a dot for each one under it.
        const int middle = top + picture_h / 2;
        const int disc = Gfx_Px(26);
        const COLOR shade = { 20, 17, 15, 170 };
        const int arrow = Gfx_Px(5);
        for (int side = 0; side < 2; side++) {
            const int cx = side == 0 ? margin + Gfx_Px(8) + disc / 2 : margin + picture_w - Gfx_Px(8) - disc / 2;
            Gfx_FillRound(cx - disc / 2, middle - disc / 2, disc, disc, disc / 2, shade);
            const int dir = side == 0 ? -1 : 1;
            Gfx_FillTriangle(cx + dir * (arrow + Gfx_Px(1)), middle, cx - dir * arrow, middle - arrow - Gfx_Px(1),
                             cx - dir * arrow, middle + arrow + Gfx_Px(1), COLOR_TEXT);
        }
        const int dot = Gfx_Px(6);
        const int gap = Gfx_Px(6);
        const int shown_dots = pictures > 12 ? 12 : pictures;
        int x = margin + picture_w / 2 - (shown_dots * dot + (shown_dots - 1) * gap) / 2;
        for (int i = 0; i < shown_dots; i++) {
            const bool lit = i == (m.picture_index < shown_dots ? m.picture_index : shown_dots - 1);
            Gfx_FillRound(x, top + picture_h + Gfx_Px(8), dot, dot, dot / 2, lit ? COLOR_GOLD : COLOR_LINE);
            x += dot + gap;
        }
    }

    int y = top;
    y += Gfx_TextWrapped(right, y, right_w, Gfx_Px(23), COLOR_TEXT, m.level.name ? m.level.name : "");
    y += Gfx_Px(6);
    draw_level_facts(&m.level, right, y, right_w, Gfx_Px(17));

    // The description, scrolled with up and down.
    const int text_top = top + picture_h + Gfx_Px(26);
    const int text_h = Gfx_Height() - Gfx_Px(58) - text_top;
    const int text_w = Gfx_Width() - 2 * margin - Gfx_Px(12);
    Gfx_Clip(margin, text_top, text_w, text_h);
    const char *const text = !m.details_loaded ? "Asking TRCustoms..."
        : m.details.description[0]               ? m.details.description
                                                 : "TRCustoms has no description of this level.";
    const int used = Gfx_TextWrapped(margin, text_top - m.scroll, text_w, Gfx_Px(18), COLOR_TEXT, text);
    Gfx_Unclip();
    if (m.scroll > used - text_h + Gfx_Px(20)) {
        m.scroll = used - text_h + Gfx_Px(20) > 0 ? used - text_h + Gfx_Px(20) : 0;
    }
    if (used > text_h) {
        // Where the text is scrolled to, at the right edge.
        const int track_x = Gfx_Width() - margin - Gfx_Px(3);
        const int thumb_h = text_h * text_h / used;
        const int thumb_y = text_top + (text_h - thumb_h) * m.scroll / (used - text_h + Gfx_Px(20));
        Gfx_FillRound(track_x, text_top, Gfx_Px(3), text_h, Gfx_Px(1), COLOR_PANEL);
        Gfx_FillRound(track_x, thumb_y, Gfx_Px(3), thumb_h, Gfx_Px(1), COLOR_GOLD);
    }
    draw_status();

    const MY_LEVEL *const mine = mine_for(m.level.id);
    const bool installed = mine != NULL && mine->installed;
    if (installed) {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_OTHER, ACTION_START, ACTION_BACK };
        const char *const texts[] = { "Play", "Profiles", "Uninstall", "Back" };
        draw_prompts(actions, texts, 4);
    } else if (m.level.unplayable) {
        const ACTION actions[] = { ACTION_BACK };
        const char *const texts[] = { "Back" };
        draw_prompts(actions, texts, 1);
    } else {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_BACK };
        const char *const texts[] = { "Download", "Back" };
        draw_prompts(actions, texts, 2);
    }
}

static void draw_keyboard(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    int y = Gfx_Px(70);
    char title[48];
    if (m.naming) {
        snprintf(title, sizeof(title), "Rename profile");
    } else {
        snprintf(title, sizeof(title), "Search TR%d levels", m.browse_game);
    }
    Gfx_Text(margin, y, Gfx_Px(21), COLOR_TEXT, ALIGN_LEFT, title);
    y += Gfx_Px(32);
    const int field_h = Gfx_Px(44);
    const int field_w = Gfx_Width() - 2 * margin;
    Gfx_FillRound(margin, y, field_w, field_h, Gfx_Px(10), COLOR_GOLD);
    Gfx_FillRound(margin + Gfx_Px(2), y + Gfx_Px(2), field_w - Gfx_Px(4), field_h - Gfx_Px(4), Gfx_Px(8), COLOR_PANEL);
    // A long name shows its end, where the typing is.
    const int room = field_w - Gfx_Px(40);
    const int full_w = Gfx_TextWidth(Gfx_Px(24), m.typed);
    const int text_x = margin + Gfx_Px(16) - (full_w > room ? full_w - room : 0);
    Gfx_Clip(margin + Gfx_Px(4), y, field_w - Gfx_Px(8), field_h);
    const int text_w = Gfx_TextMiddle(text_x, y + field_h / 2, Gfx_Px(24), COLOR_TEXT, ALIGN_LEFT, m.typed);
    if (SDL_GetTicks() / 500 % 2) {
        Gfx_FillRect(text_x + Gfx_Px(2) + text_w, y + Gfx_Px(11), Gfx_Px(2), field_h - Gfx_Px(22), COLOR_GOLD);
    }
    Gfx_Unclip();
    y += field_h + Gfx_Px(16);

    const int gap = Gfx_Px(6);
    const int key_w = (Gfx_Width() - 2 * margin - (KEY_COLS - 1) * gap) / KEY_COLS;
    const int key_h = Gfx_Px(46);
    const int left = (Gfx_Width() - KEY_COLS * key_w - (KEY_COLS - 1) * gap) / 2;
    for (int r = 0; r < KEY_ROW_COUNT; r++) {
        for (int c = 0; c < KEY_COLS; c++) {
            const bool selected = r == m.key_row && c == m.key_col;
            const int x = left + c * (key_w + gap);
            const int top = y + r * (key_h + gap);
            Gfx_FillRound(x, top, key_w, key_h, Gfx_Px(8), selected ? COLOR_GOLD : COLOR_PANEL);
            const char key = KEY_ROWS[r][c];
            const bool lower = m.naming && !m.capitals && key >= 'A' && key <= 'Z';
            const char label[2] = { (char)(lower ? key - 'A' + 'a' : key), '\0' };
            Gfx_TextMiddle(x + key_w / 2, top + key_h / 2, Gfx_Px(22), selected ? COLOR_BACKGROUND : COLOR_TEXT,
                           ALIGN_CENTER, label);
        }
    }

    if (m.naming) {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_ACCOUNT, ACTION_BACK, ACTION_TAB_LEFT, ACTION_START };
        const char *const texts[] = { "Type", "Space", m.typed[0] ? "Delete" : "Cancel",
                                      m.capitals ? "abc" : "ABC", "Save" };
        draw_status();
        draw_prompts(actions, texts, 5);
    } else {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_ACCOUNT, ACTION_BACK, ACTION_START };
        const char *const texts[] = { "Type", "Space", m.typed[0] ? "Delete" : "Cancel", "Search" };
        draw_prompts(actions, texts, 4);
    }
}

// A bar that sweeps while the length of the wait is unknown.
static void draw_sweep(const int x, const int y, const int width)
{
    const int height = Gfx_Px(8);
    Gfx_FillRound(x, y, width, height, height / 2, COLOR_PANEL);
    const int part = width / 4;
    const int travel = width - part;
    const int phase = (int)(SDL_GetTicks() % 1600);
    const int offset = phase < 800 ? travel * phase / 800 : travel * (1600 - phase) / 800;
    Gfx_FillRound(x + offset, y, part, height, height / 2, COLOR_GOLD);
}

static void draw_convert(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    const int width = Gfx_Width() - 2 * margin;
    int y = Gfx_Px(110);
    y += Gfx_TextWrapped(margin, y, width, Gfx_Px(26), COLOR_TEXT, m.convert_level.name ? m.convert_level.name : "");
    y += Gfx_Px(24);
    draw_sweep(margin, y, width);
    y += Gfx_Px(28);
    char line[128];
    if (m.convert.state == PACKAGE_QUEUED && m.convert.position > 1) {
        snprintf(line, sizeof(line), "Waiting its turn on tombs.nexus: number %d", m.convert.position);
    } else {
        snprintf(line, sizeof(line), "Converting it for TRX on tombs.nexus");
    }
    Gfx_Text(margin, y, Gfx_Px(20), COLOR_GOLD, ALIGN_LEFT, line);
    y += Gfx_Px(36);
    Gfx_TextWrapped(margin, y, width, Gfx_Px(18), COLOR_DIM,
                    "The server turns the level into a package TRX plays, with what it needs of "
                    "the original game. It usually takes a few seconds; then the download starts.");

    const ACTION actions[] = { ACTION_BACK };
    const char *const texts[] = { "Back" };
    draw_prompts(actions, texts, 1);
}

// "18 Dec 2026" from an ISO time.
static void format_day(char *const out, const size_t size, const char *const iso)
{
    static const char *const months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int year, month, day;
    if (sscanf(iso, "%d-%d-%d", &year, &month, &day) == 3 && month >= 1 && month <= 12) {
        snprintf(out, size, "%d %s %d", day, months[month - 1], year);
    } else {
        snprintf(out, size, "%s", "");
    }
}

static void draw_profiles(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    const int width = Gfx_Width() - 2 * margin;
    const GAME *const game = profiles_game();
    int y = Gfx_Px(70);
    Gfx_Text(margin, y, Gfx_Px(23), COLOR_TEXT, ALIGN_LEFT, game ? game->name : "");
    y += Gfx_Px(32);
    Gfx_Text(margin, y, Gfx_Px(17), COLOR_DIM, ALIGN_LEFT,
             m.account ? "Each profile is one set of saves, the same on every device."
                       : "Each profile is one set of saves. Sign in to keep them in the cloud.");
    y += Gfx_Px(34);

    const int rows = m.profiles.count + 1;
    const int visible = rows_visible(y);
    const int first = list_first(m.profile_selected, rows, visible);
    for (int i = first; i < rows && i < first + visible; i++) {
        const int top = y + (i - first) * ROW_PITCH;
        draw_row(margin, top, width, ROW_H, i == m.profile_selected);
        if (i < m.profiles.count) {
            const PROFILE_ITEM *const item = &m.profiles.items[i];
            char day[32];
            format_day(day, sizeof(day), item->when);
            char *const when = item->played ? xasprintf("Played %s", day) : xstrdup("Not played yet");
            draw_row_text(margin, top, width, item->name, COLOR_TEXT, when, COLOR_DIM);
            free(when);
        } else {
            draw_row_text(margin, top, width, "+  New profile", COLOR_GOLD, NULL, COLOR_DIM);
        }
    }
    draw_status();

    if (m.profile_selected < m.profiles.count) {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_OTHER, ACTION_ACCOUNT, ACTION_BACK };
        const char *const texts[] = { "Play", "Rename", "Delete", "Back" };
        draw_prompts(actions, texts, 4);
    } else {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_BACK };
        const char *const texts[] = { "Play", "Back" };
        draw_prompts(actions, texts, 2);
    }
}

static void draw_delete_profile(void)
{
    draw_header();
    if (m.profile_selected >= m.profiles.count) {
        return;
    }
    const PROFILE_ITEM *const item = &m.profiles.items[m.profile_selected];
    const int margin = Gfx_Px(20);
    const int width = Gfx_Width() - 2 * margin;
    int y = Gfx_Px(110);
    Gfx_Text(margin, y, Gfx_Px(21), COLOR_DIM, ALIGN_LEFT, "Delete this profile?");
    y += Gfx_Px(34);
    y += Gfx_TextWrapped(margin, y, width, Gfx_Px(28), COLOR_TEXT, item->name);
    y += Gfx_Px(22);
    Gfx_TextWrapped(margin, y, width, Gfx_Px(20), COLOR_TEXT,
                    item->synced ? "Its saves go from this card and from your tombs.nexus cloud, "
                                   "on every device. This cannot be undone."
                                 : "Its saves go from this card. This cannot be undone.");
    draw_status();

    const ACTION actions[] = { ACTION_CONFIRM, ACTION_BACK };
    const char *const texts[] = { "Delete", "Cancel" };
    draw_prompts(actions, texts, 2);
}

static void draw_uninstall(void)
{
    draw_header();
    const bool running = m.job == JOB_UNINSTALL;
    const int margin = Gfx_Px(20);
    const int width = Gfx_Width() - 2 * margin;
    int y = Gfx_Px(110);
    Gfx_Text(margin, y, Gfx_Px(21), COLOR_DIM, ALIGN_LEFT, running ? "Uninstalling" : "Uninstall from this device?");
    y += Gfx_Px(34);
    y += Gfx_TextWrapped(margin, y, width, Gfx_Px(28), COLOR_TEXT,
                         m.uninstall_game.name ? m.uninstall_game.name : "");
    y += Gfx_Px(22);
    if (running) {
        draw_sweep(margin, y, width);
        return;
    }
    char size[32];
    format_size(size, sizeof(size), m.uninstall_size);
    char *const text = xasprintf("This frees %s. Your profiles and saves are kept, and you can download it "
                                 "again at any time.", size);
    Gfx_TextWrapped(margin, y, width, Gfx_Px(20), COLOR_TEXT, text);
    free(text);
    draw_status();

    const ACTION actions[] = { ACTION_CONFIRM, ACTION_BACK };
    const char *const texts[] = { "Uninstall", "Cancel" };
    draw_prompts(actions, texts, 2);
}

static void draw_pair(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    const int top = Gfx_Px(76);
    const int bottom = Gfx_Height() - Gfx_Px(52);

    int qr_right = margin;
    if (m.qr_ok) {
        const int modules = qrcodegen_getSize(m.qr);
        const int quiet = 4;
        const int pixel = (bottom - top) / (modules + 2 * quiet);
        const int side = pixel * (modules + 2 * quiet);
        Gfx_FillRound(margin, top, side, side, Gfx_Px(10), COLOR_WHITE);
        for (int y = 0; y < modules; y++) {
            for (int x = 0; x < modules; x++) {
                if (qrcodegen_getModule(m.qr, x, y)) {
                    Gfx_FillRect(margin + (x + quiet) * pixel, top + (y + quiet) * pixel,
                                 pixel, pixel, COLOR_BLACK);
                }
            }
        }
        qr_right = margin + side + Gfx_Px(20);
    }

    const int width = Gfx_Width() - qr_right - margin;
    int y = top;
    // The heading is about the browser, not Steam: people who read "Steam"
    // reach for the Steam app's scanner, which cannot open this link.
    if (m.qr_ok) {
        y += Gfx_TextWrapped(qr_right, y, width, Gfx_Px(36), COLOR_GOLD,
                             "Open this link in your phone's browser");
        y += Gfx_Px(14);
        y += Gfx_TextWrapped(qr_right, y, width, Gfx_Px(28), COLOR_TEXT,
                             "Scan with your camera app, then sign into Steam");
        y += Gfx_Px(14);
        y += Gfx_TextWrapped(qr_right, y, width, Gfx_Px(24), COLOR_DIM,
                             "Not the Steam app: its scanner cannot open this link.");
        y += Gfx_Px(14);
        const int dots = (int)(SDL_GetTicks() / 500 % 4);
        char waiting[64];
        snprintf(waiting, sizeof(waiting), "Waiting for you to sign in%.*s", dots, "...");
        Gfx_Text(qr_right, y, Gfx_Px(24), COLOR_DIM, ALIGN_LEFT, waiting);
    } else {
        Gfx_Text(qr_right, y, Gfx_Px(34), COLOR_GOLD, ALIGN_LEFT, "Sign in");
        y += Gfx_Px(48);
        Gfx_TextWrapped(qr_right, y, width, Gfx_Px(26), COLOR_TEXT,
                        "Asking the server to start a sign-in...");
    }

    const ACTION actions[] = { ACTION_BACK };
    const char *const texts[] = { "Cancel" };
    draw_prompts(actions, texts, 1);
}

static void draw_download(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    const int width = Gfx_Width() - 2 * margin;
    int y = Gfx_Px(110);
    y += Gfx_TextWrapped(margin, y, width, Gfx_Px(26), COLOR_TEXT, m.download_name ? m.download_name : "");
    y += Gfx_Px(24);

    int64_t done, total;
    Task_GetProgress(&done, &total);
    const bool unpacking = SDL_AtomicGet(&m.unpacking) != 0;
    const int bar_h = Gfx_Px(8);
    if (total > 0) {
        Gfx_FillRound(margin, y, width, bar_h, bar_h / 2, COLOR_PANEL);
        const int fill = (int)(width * (done > total ? total : done) / total);
        Gfx_FillRound(margin, y, fill > bar_h ? fill : bar_h, bar_h, bar_h / 2, COLOR_GOLD);
    } else {
        draw_sweep(margin, y, width);
    }
    y += Gfx_Px(28);

    char line[128];
    if (unpacking) {
        snprintf(line, sizeof(line), "Unpacking...");
    } else if (total > 0) {
        char a[32], b[32];
        format_size(a, sizeof(a), done * 1024);
        format_size(b, sizeof(b), total * 1024);
        snprintf(line, sizeof(line), "%s of %s", a, b);
        char percent[16];
        snprintf(percent, sizeof(percent), "%d%%", (int)(100 * (done > total ? total : done) / total));
        Gfx_Text(margin + width, y, Gfx_Px(20), COLOR_GOLD, ALIGN_RIGHT, percent);
    } else {
        snprintf(line, sizeof(line), "Connecting...");
    }
    if (Task_IsCancelled()) {
        snprintf(line, sizeof(line), "Stopping...");
    }
    Gfx_Text(margin, y, Gfx_Px(20), COLOR_DIM, ALIGN_LEFT, line);

    const ACTION actions[] = { ACTION_BACK };
    const char *const texts[] = { unpacking ? "Stop" : "Pause" };
    draw_prompts(actions, texts, 1);
}

static void draw_no_trx(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    Gfx_TextWrapped(
        margin, Gfx_Px(90), Gfx_Width() - 2 * margin, Gfx_Px(22), COLOR_TEXT,
        "Tombs Nexus plays your games with the TRX port, which is not "
        "installed. Get it at github.com/goldfish-g/TRX/releases, then open this again.");
    const ACTION actions[] = { ACTION_BACK };
    const char *const texts[] = { "Quit" };
    draw_prompts(actions, texts, 1);
}

static void draw(void)
{
    Gfx_Clear(COLOR_BACKGROUND);
    switch (m.screen) {
    case SCREEN_HOME:
        draw_home();
        break;
    case SCREEN_PAIR:
        draw_pair();
        break;
    case SCREEN_DOWNLOAD:
        draw_download();
        break;
    case SCREEN_PROFILES:
        draw_profiles();
        break;
    case SCREEN_DELETE_PROFILE:
        draw_delete_profile();
        break;
    case SCREEN_UNINSTALL:
        draw_uninstall();
        break;
    case SCREEN_LEVEL:
        draw_level();
        break;
    case SCREEN_KEYBOARD:
        draw_keyboard();
        break;
    case SCREEN_CONVERT:
        draw_convert();
        break;
    case SCREEN_NO_TRX:
        draw_no_trx();
        break;
    }
    Gfx_Present();
}

// ------------------------------------------------------------------ main


// What the screens fetch by themselves while nothing else runs: TRCustoms'
// pages as the list is scrolled, pictures, and a conversion's progress.
static void background_work(void)
{
    if (m.job != JOB_NONE) {
        return;
    }
    const Uint32 now = SDL_GetTicks();
    if (m.screen == SCREEN_CONVERT && SDL_TICKS_PASSED(now, m.next_convert_poll)) {
        request_package();
        return;
    }
    if (m.screen == SCREEN_HOME && m.tab == TAB_BROWSE && m.online
        && (!m.browse_loaded
            || (m.browse_selected >= m.browse.count - 4 && m.browse.page < m.browse.pages))) {
        browse_fetch();
        return;
    }
    const char *wanted = NULL;
    const char *have = NULL;
    if (m.screen == SCREEN_LEVEL) {
        wanted = level_picture_path();
        have = m.picture_path;
    } else if (m.screen == SCREEN_HOME && SDL_TICKS_PASSED(now, m.selection_moved + 250)) {
        if (m.tab == TAB_BROWSE && m.browse.count > 0) {
            wanted = m.browse.items[m.browse_selected].cover;
        } else if (m.tab == TAB_MINE && m.mine.count > 0) {
            wanted = m.mine.items[m.mine_selected].summary.cover;
        }
        have = m.preview_path;
    }
    if (wanted != NULL && m.online && (have == NULL || strcmp(wanted, have) != 0)) {
        clear_io();
        m.io.picture_path = xstrdup(wanted);
        start_job(JOB_PICTURE, job_picture);
    }
}

static void usage(void)
{
    fprintf(stderr,
            "usage: nexus --data DIR --trx DIR --out FILE --font FILE [--ca FILE] [--windowed] [--sync-only]\n");
}

int main(int argc, char **argv)
{
    Crash_Install();
    const char *font = NULL;
    const char *ca = NULL;
    bool windowed = false;
    bool sync_only = false;
    for (int i = 1; i < argc; i++) {
        const char *const arg = argv[i];
        const char *const next = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(arg, "--data") && next) {
            m.data_dir = xstrdup(argv[++i]);
        } else if (!strcmp(arg, "--trx") && next) {
            m.trx_dir = xstrdup(argv[++i]);
        } else if (!strcmp(arg, "--out") && next) {
            m.out_path = xstrdup(argv[++i]);
        } else if (!strcmp(arg, "--font") && next) {
            font = argv[++i];
        } else if (!strcmp(arg, "--ca") && next) {
            ca = argv[++i];
        } else if (!strcmp(arg, "--windowed")) {
            windowed = true;
        } else if (!strcmp(arg, "--sync-only")) {
            sync_only = true;
        } else {
            usage();
            return EXIT_FATAL;
        }
    }
    if (m.data_dir == NULL || m.trx_dir == NULL || m.out_path == NULL || font == NULL) {
        usage();
        return EXIT_FATAL;
    }
    m.root = xasprintf("%s/trx", m.data_dir);
    {
        // The first builds kept one folder of saves for everything; it was
        // never written to by a release, so it goes when empty.
        char *const saves = xasprintf("%s/profiles/local/saves", m.data_dir);
        char *const local = xasprintf("%s/profiles/local", m.data_dir);
        rmdir(saves);
        rmdir(local);
        free(local);
        free(saves);
    }
    unlink(m.out_path);
    if (!make_dirs(m.root)) {
        log_error("cannot create %s", m.root);
        return EXIT_FATAL;
    }
    // Back from a game: its settings go back to its profile.
    Settings_TakeBack(m.data_dir);

    // Syncs the cloud saves and nothing else, for testing over SSH.
    if (sync_only) {
        if (!Net_Init(ca)) {
            return EXIT_FATAL;
        }
        load_session();
        CLOUD_RESULT result;
        const bool ok = Cloud_Sync(m.data_dir, &result);
        printf("sync %s: %s (%d failed)\n", ok ? "ok" : "failed", result.message, result.failed);
        Net_Shutdown();
        return ok ? EXIT_PLAY : EXIT_QUIT;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        log_error("SDL_Init: %s", SDL_GetError());
        return EXIT_FATAL;
    }
    if (!Gfx_Init(font, windowed) || !Net_Init(ca)) {
        SDL_Quit();
        return EXIT_FATAL;
    }
    Input_Init();
    {
        // The logo sits beside the font, in the port's directory.
        char *const dir = xstrdup(font);
        char *const slash = strrchr(dir, '/');
        const char *const home = slash ? (*slash = '\0', dir) : ".";
        char *const mark = xasprintf("%s/logo-mark.png", home);
        char *const word = xasprintf("%s/logo-word.png", home);
        m_LogoMark = Gfx_LoadImage(mark);
        m_LogoWord = Gfx_LoadImage(word);
        free(mark);
        free(word);
        free(dir);
    }

    m.exit_code = EXIT_QUIT;
    m.browse_game = 1;
    Stats_Init(m.data_dir);
    Stats_EndPlay();
    Stats_Open();
    char *const trx_binary = xasprintf("%s/TRX", m.trx_dir);
    if (!file_exists(trx_binary)) {
        m.screen = SCREEN_NO_TRX;
    } else {
        load_session();
        load_cached_catalog();
        load_mine();
        start_refresh();
    }
    free(trx_binary);

    while (!m.quit) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            handle_action(Input_FromEvent(&event));
        }
        handle_action(Input_Repeat());

        if (m.job != JOB_NONE && Task_Collect(NULL)) {
            finish_job();
        }
        if (m.screen == SCREEN_PAIR && m.job == JOB_NONE && m.pair_state != NULL
            && SDL_TICKS_PASSED(SDL_GetTicks(), m.next_poll)) {
            clear_io();
            m.io.state = xstrdup(m.pair_state);
            start_job(JOB_PAIR_POLL, job_pair_poll);
        }
        background_work();
        draw();
    }

    Task_Cancel();
    Task_Wait();
    clear_io();
    Cloud_FreeProfiles(&m.profiles);
    free(m.rename_id);
    free_game(&m.uninstall_game);
    Api_FreeCatalog(&m.catalog);
    Gfx_FreeImage(m_LogoMark);
    Gfx_FreeImage(m_LogoWord);
    Input_Shutdown();
    Stats_Shutdown();
    Net_Shutdown();
    Gfx_Shutdown();
    SDL_Quit();
    log_info("exit %d%s%s", m.exit_code, m.exit_code == EXIT_PLAY ? ": play " : "",
             m.exit_code == EXIT_PLAY ? m.play_mod : "");
    return m.exit_code;
}
