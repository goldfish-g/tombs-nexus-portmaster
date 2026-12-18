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

static const COLOR COLOR_BACKGROUND = { 18, 16, 14, 255 };
static const COLOR COLOR_PANEL = { 38, 33, 28, 255 };
static const COLOR COLOR_SELECTED = { 70, 56, 36, 255 };
static const COLOR COLOR_GOLD = { 214, 172, 102, 255 };
static const COLOR COLOR_TEXT = { 238, 232, 220, 255 };
static const COLOR COLOR_DIM = { 160, 150, 134, 255 };
static const COLOR COLOR_ERROR = { 232, 112, 96, 255 };
static const COLOR COLOR_WHITE = { 255, 255, 255, 255 };
static const COLOR COLOR_BLACK = { 0, 0, 0, 255 };

typedef enum {
    SCREEN_HOME,
    SCREEN_PAIR,
    SCREEN_DOWNLOAD,
    SCREEN_PROFILES,
    SCREEN_NO_TRX,
} SCREEN;

typedef enum {
    JOB_NONE,
    JOB_REFRESH,
    JOB_PAIR_START,
    JOB_PAIR_POLL,
    JOB_DOWNLOAD,
    JOB_PREPARE,
} JOB;

// What a job reads and writes; the menu touches it only while no job runs.
typedef struct {
    // in
    char *state;
    GAME game;
    bool signed_in;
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

    PROFILE_LIST profiles;
    int profile_selected;
    char *profiles_game; // its catalog id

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
        m.io.ok = Install_Archive(zip_path, m.root, on_unpack_progress, &error)
            && Install_MarkInstalled(m.data_dir, game->id);
        if (m.io.ok) {
            unlink(zip_path);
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
    return 0;
}

static void clear_io(void)
{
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
    m.play_mod = xstrdup(game->mod);
    m.play_saves = Cloud_SavesDir(m.data_dir, id, game->mod);
    free(id);
    set_status(false, m.io.signed_in ? "Fetching your saves..." : "Getting %s ready...", game->name);
    start_job(JOB_PREPARE, job_prepare);
}

static void open_profiles(const GAME *const game)
{
    Cloud_FreeProfiles(&m.profiles);
    m.profiles = Cloud_ListProfiles(m.data_dir, game->mod);
    m.profile_selected = 0;
    free(m.profiles_game);
    m.profiles_game = xstrdup(game->id);
    m.screen = SCREEN_PROFILES;
}

static GAME *profiles_game(void)
{
    for (int i = 0; i < m.catalog.count; i++) {
        if (m.profiles_game && strcmp(m.catalog.games[i].id, m.profiles_game) == 0) {
            return &m.catalog.games[i];
        }
    }
    return NULL;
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
        } else {
            set_status(!Task_IsCancelled(), "%s", m.io.message);
        }
        break;

    case JOB_PREPARE:
        if (!m.io.ok) {
            set_status(true, "%s", m.io.message);
            break;
        }
        if (m.io.signed_in && !m.io.synced) {
            log_error("Playing without syncing: %s", m.io.sync.message);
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
        m.exit_code = EXIT_PLAY;
        m.quit = true;
        break;

    case JOB_NONE:
        break;
    }
    clear_io();
}

// ---------------------------------------------------------------- actions

static void home_action(const ACTION action)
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
    case ACTION_BACK:
    case ACTION_QUIT:
        m.exit_code = EXIT_QUIT;
        m.quit = true;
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
    case ACTION_BACK:
        if (!Task_IsRunning()) {
            m.screen = SCREEN_HOME;
        }
        break;
    default:
        break;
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
static void draw_prompts(const ACTION *const actions, const char *const *const texts, const int count)
{
    const int size = Gfx_Px(20);
    const int y = Gfx_Height() - Gfx_Px(36);
    const int box = Gfx_Px(24);
    int x = Gfx_Width() - Gfx_Px(20);
    for (int i = count - 1; i >= 0; i--) {
        const int text_width = Gfx_TextWidth(size, texts[i]);
        x -= text_width;
        Gfx_Text(x, y, size, COLOR_TEXT, ALIGN_LEFT, texts[i]);
        x -= Gfx_Px(8) + box;
        Gfx_FillRect(x, y + Gfx_Px(1), box, box, COLOR_GOLD);
        Gfx_Text(x + box / 2, y + Gfx_Px(1), size, COLOR_BLACK, ALIGN_CENTER, Input_Label(actions[i]));
        x -= Gfx_Px(22);
    }
}

static void draw_header(void)
{
    const int margin = Gfx_Px(20);
    Gfx_Text(margin, Gfx_Px(14), Gfx_Px(34), COLOR_GOLD, ALIGN_LEFT, "Tombs Nexus");
    const char *who = m.account ? m.account : (m.online ? "Not signed in" : "Offline");
    if (!m.refreshed && m.account == NULL) {
        who = "Connecting...";
    }
    Gfx_Text(Gfx_Width() - margin, Gfx_Px(24), Gfx_Px(20), COLOR_DIM, ALIGN_RIGHT, who);
    Gfx_FillRect(margin, Gfx_Px(60), Gfx_Width() - 2 * margin, Gfx_Px(2), COLOR_GOLD);
}

static void draw_status(void)
{
    if (m.status[0] == '\0' || SDL_TICKS_PASSED(SDL_GetTicks(), m.status_until)) {
        return;
    }
    const int margin = Gfx_Px(20);
    Gfx_TextWrapped(
        margin, Gfx_Height() - Gfx_Px(92), Gfx_Width() - 2 * margin,
        Gfx_Px(18), m.status_is_error ? COLOR_ERROR : COLOR_GOLD, m.status);
}

static void draw_home(void)
{
    draw_header();
    const int margin = Gfx_Px(20);
    const int row = Gfx_Px(34);
    const int top = Gfx_Px(76);
    const int size = Gfx_Px(22);

    if (m.catalog.count == 0) {
        Gfx_TextWrapped(
            margin, top, Gfx_Width() - 2 * margin, size, COLOR_DIM,
            m.refreshed ? "The server offers no games right now. Press Y to try again."
                        : "Asking the server what it offers...");
    }
    const int visible = (Gfx_Height() - top - Gfx_Px(110)) / row;
    int first = m.selected - visible / 2;
    if (first > m.catalog.count - visible) {
        first = m.catalog.count - visible;
    }
    if (first < 0) {
        first = 0;
    }
    for (int i = first; i < m.catalog.count && i < first + visible; i++) {
        const GAME *const game = &m.catalog.games[i];
        const int y = top + (i - first) * row;
        const bool selected = i == m.selected;
        Gfx_FillRect(margin, y, Gfx_Width() - 2 * margin, row - Gfx_Px(4),
                     selected ? COLOR_SELECTED : COLOR_PANEL);
        if (selected) {
            Gfx_FillRect(margin, y, Gfx_Px(4), row - Gfx_Px(4), COLOR_GOLD);
        }
        Gfx_Text(margin + Gfx_Px(14), y + Gfx_Px(3), size, COLOR_TEXT, ALIGN_LEFT, game->name);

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
        Gfx_Text(Gfx_Width() - margin - Gfx_Px(14), y + Gfx_Px(5), Gfx_Px(18),
                 right_color, ALIGN_RIGHT, right);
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
        Gfx_Text(margin, Gfx_Height() - Gfx_Px(92), Gfx_Px(18), COLOR_DIM, ALIGN_LEFT, hint);
    }
    draw_status();

    const char *confirm = "Play";
    if (game != NULL && !Install_IsInstalled(m.data_dir, game->id)) {
        confirm = game->unlocked ? "Download" : (m.account ? "Play" : "Sign in");
    }
    const bool installed = game != NULL && Install_IsInstalled(m.data_dir, game->id);
    if (installed) {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_OTHER, ACTION_ACCOUNT, ACTION_BACK };
        const char *const texts[] = { confirm, "Profiles", m.account ? "Sign out" : "Sign in", "Quit" };
        draw_prompts(actions, texts, 4);
    } else {
        const ACTION actions[] = { ACTION_CONFIRM, ACTION_ACCOUNT, ACTION_BACK };
        const char *const texts[] = { confirm, m.account ? "Sign out" : "Sign in", "Quit" };
        draw_prompts(actions, texts, 3);
    }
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
    const int row = Gfx_Px(40);
    const int size = Gfx_Px(24);
    const GAME *const game = profiles_game();
    int y = Gfx_Px(72);
    Gfx_Text(margin, y, Gfx_Px(26), COLOR_GOLD, ALIGN_LEFT, game ? game->name : "");
    y += Gfx_Px(36);
    Gfx_Text(margin, y, Gfx_Px(18), COLOR_DIM, ALIGN_LEFT,
             m.account ? "Each profile is one set of saves, the same on every device."
                       : "Each profile is one set of saves. Sign in to keep them in the cloud.");
    y += Gfx_Px(32);

    const int rows = m.profiles.count + 1;
    const int visible = (Gfx_Height() - y - Gfx_Px(110)) / row;
    int first = m.profile_selected - visible / 2;
    if (first > rows - visible) {
        first = rows - visible;
    }
    if (first < 0) {
        first = 0;
    }
    for (int i = first; i < rows && i < first + visible; i++) {
        const int top = y + (i - first) * row;
        const bool selected = i == m.profile_selected;
        Gfx_FillRect(margin, top, Gfx_Width() - 2 * margin, row - Gfx_Px(4),
                     selected ? COLOR_SELECTED : COLOR_PANEL);
        if (selected) {
            Gfx_FillRect(margin, top, Gfx_Px(4), row - Gfx_Px(4), COLOR_GOLD);
        }
        if (i < m.profiles.count) {
            const PROFILE_ITEM *const item = &m.profiles.items[i];
            Gfx_Text(margin + Gfx_Px(14), top + Gfx_Px(4), size, COLOR_TEXT, ALIGN_LEFT, item->name);
            char day[32];
            format_day(day, sizeof(day), item->when);
            char *const when = item->played ? xasprintf("Played %s", day) : xstrdup("Not played yet");
            Gfx_Text(Gfx_Width() - margin - Gfx_Px(14), top + Gfx_Px(8), Gfx_Px(18), COLOR_DIM,
                     ALIGN_RIGHT, when);
            free(when);
        } else {
            Gfx_Text(margin + Gfx_Px(14), top + Gfx_Px(4), size, COLOR_GOLD, ALIGN_LEFT,
                     "+ New profile");
        }
    }
    draw_status();

    const ACTION actions[] = { ACTION_CONFIRM, ACTION_BACK };
    const char *const texts[] = { "Play", "Back" };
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
        Gfx_FillRect(margin, top, side, side, COLOR_WHITE);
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
    int y = Gfx_Px(120);
    Gfx_Text(Gfx_Width() / 2, y, Gfx_Px(28), COLOR_TEXT, ALIGN_CENTER,
             m.download_name ? m.download_name : "");
    y += Gfx_Px(56);

    int64_t done, total;
    Task_GetProgress(&done, &total);
    const bool unpacking = SDL_AtomicGet(&m.unpacking) != 0;
    Gfx_OutlineRect(margin, y, width, Gfx_Px(24), Gfx_Px(2), COLOR_GOLD);
    if (total > 0) {
        const int fill = (int)((width - Gfx_Px(8)) * (done > total ? total : done) / total);
        Gfx_FillRect(margin + Gfx_Px(4), y + Gfx_Px(4), fill, Gfx_Px(16), COLOR_GOLD);
    }
    y += Gfx_Px(40);

    char line[128];
    if (unpacking) {
        snprintf(line, sizeof(line), "Unpacking...");
    } else if (total > 0) {
        char a[32], b[32];
        format_size(a, sizeof(a), done * 1024);
        format_size(b, sizeof(b), total * 1024);
        snprintf(line, sizeof(line), "Downloading: %s of %s", a, b);
    } else {
        snprintf(line, sizeof(line), "Connecting...");
    }
    if (Task_IsCancelled()) {
        snprintf(line, sizeof(line), "Stopping...");
    }
    Gfx_Text(Gfx_Width() / 2, y, Gfx_Px(20), COLOR_DIM, ALIGN_CENTER, line);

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
        "installed. Install TRX from PortMaster, then open Tombs Nexus again.");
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
    case SCREEN_NO_TRX:
        draw_no_trx();
        break;
    }
    Gfx_Present();
}

// ------------------------------------------------------------------ main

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

    m.exit_code = EXIT_QUIT;
    char *const trx_binary = xasprintf("%s/TRX", m.trx_dir);
    if (!file_exists(trx_binary)) {
        m.screen = SCREEN_NO_TRX;
    } else {
        load_session();
        load_cached_catalog();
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
        draw();
    }

    Task_Cancel();
    Task_Wait();
    clear_io();
    Cloud_FreeProfiles(&m.profiles);
    Api_FreeCatalog(&m.catalog);
    Input_Shutdown();
    Net_Shutdown();
    Gfx_Shutdown();
    SDL_Quit();
    log_info("exit %d%s%s", m.exit_code, m.exit_code == EXIT_PLAY ? ": play " : "",
             m.exit_code == EXIT_PLAY ? m.play_mod : "");
    return m.exit_code;
}
