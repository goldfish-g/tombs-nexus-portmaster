#include "install.h"

#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <miniz.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void fail(INSTALL_ERROR *const error, const char *const fmt, const char *const detail)
{
    if (error != NULL) {
        snprintf(error->message, sizeof(error->message), fmt, detail);
    }
}

// Whether path is in one of the directories in dirs, one per line, each with
// its slash at the end.
static bool in_dirs(const char *const dirs, const char *const path)
{
    for (const char *line = dirs; *line != '\0';) {
        const size_t length = strcspn(line, "\n");
        if (length > 0 && strncmp(line, path, length) == 0) {
            return true;
        }
        line += length + (line[length] == '\n');
    }
    return false;
}

static void add_dir(char **const dirs, const char *const dir, const size_t length)
{
    char *const next = xasprintf("%s%.*s\n", *dirs, (int)length, dir);
    free(*dirs);
    *dirs = next;
}

bool Install_Archive(
    const char *const zip_path, const char *const root,
    int (*const progress)(int share), char **const dirs, INSTALL_ERROR *const error)
{
    *dirs = xstrdup("");
    mz_zip_archive zip;
    memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, zip_path, 0)) {
        fail(error, "The download is not a readable archive (%s).",
             mz_zip_get_error_string(mz_zip_get_last_error(&zip)));
        return false;
    }

    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    bool ok = true;
    for (mz_uint i = 0; ok && i < count; i++) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st)) {
            fail(error, "%s", "The archive's index is damaged.");
            ok = false;
            break;
        }
        if (st.m_is_directory) {
            continue;
        }
        // Games only: an archive never writes outside games/.
        if (strncmp(st.m_filename, "games/", 6) != 0
            || !is_safe_relative_path(st.m_filename)) {
            fail(error, "The archive holds a file it should not: %s", st.m_filename);
            ok = false;
            break;
        }
        char *const path = xasprintf("%s/%s", root, st.m_filename);
        char *const tmp = xasprintf("%s.tmp", path);
        ok = make_parent_dirs(path)
            && mz_zip_reader_extract_to_file(&zip, i, tmp, 0)
            && rename(tmp, path) == 0;
        if (!ok) {
            remove(tmp);
            fail(error, "Could not write %s; is the card full?", st.m_filename);
        }
        free(tmp);
        free(path);
        // A game's files are in directories of games/, never in it itself.
        const size_t dir = (size_t)(strrchr(st.m_filename, '/') + 1 - st.m_filename);
        if (ok && dir > strlen("games/") && !in_dirs(*dirs, st.m_filename)) {
            add_dir(dirs, st.m_filename, dir);
        }
        if (ok && progress != NULL && progress((int)((i + 1) * 1000ULL / count))) {
            fail(error, "%s", "Stopped.");
            ok = false;
        }
    }
    mz_zip_reader_end(&zip);
    return ok;
}

// Whether the copy matches the original: same size and modification time,
// which the copy is given.
static bool up_to_date(const char *const from, const char *const to)
{
    struct stat a, b;
    return stat(from, &a) == 0 && stat(to, &b) == 0 && a.st_size == b.st_size
        && a.st_mtim.tv_sec == b.st_mtim.tv_sec;
}

static void copy_mtime(const char *const from, const char *const to)
{
    struct stat st;
    if (stat(from, &st) == 0) {
        const struct timespec times[2] = { st.st_atim, st.st_mtim };
        utimensat(AT_FDCWD, to, times, 0);
    }
}

bool Install_MirrorTrx(
    const char *const trx_dir, const char *const root, INSTALL_ERROR *const error)
{
    char *const list_path = xasprintf("%s/ship-files.txt", trx_dir);
    char *list;
    if (!read_file(list_path, &list, NULL)) {
        free(list_path);
        fail(error, "%s",
             "The installed TRX port is too old for Tombs Nexus: update TRX.");
        return false;
    }
    free(list_path);

    bool ok = true;
    int copied = 0;
    for (char *line = strtok(list, "\n"); ok && line != NULL; line = strtok(NULL, "\n")) {
        const size_t length = strlen(line);
        if (length > 0 && line[length - 1] == '\r') {
            line[length - 1] = '\0';
        }
        // What TRX reads from its home: games, settings, scripts and modules.
        if ((strncmp(line, "games/", 6) != 0 && strncmp(line, "cfg/", 4) != 0
             && strncmp(line, "scripts/", 8) != 0 && strncmp(line, "modules/", 8) != 0)
            || !is_safe_relative_path(line)) {
            continue;
        }
        char *const from = xasprintf("%s/%s", trx_dir, line);
        char *const to = xasprintf("%s/%s", root, line);
        if (file_exists(from) && !up_to_date(from, to)) {
            // A hard link shares the port's copy; cards without them, such
            // as exFAT ones, get a copy instead.
            unlink(to);
            ok = (make_parent_dirs(to) && link(from, to) == 0)
                || (copy_file(from, to) && (copy_mtime(from, to), true));
            if (ok) {
                copied++;
            } else {
                fail(error, "Could not copy %s from TRX.", line);
            }
        }
        free(from);
        free(to);
    }
    free(list);
    if (copied > 0) {
        log_info("mirrored %d file(s) from TRX", copied);
    }
    return ok;
}

static char *marker_path(const char *const data_dir, const char *const id)
{
    return xasprintf("%s/installed/%s", data_dir, id);
}

bool Install_MarkInstalled(
    const char *const data_dir, const char *const id, const char *const dirs)
{
    char *const path = marker_path(data_dir, id);
    const bool ok = write_file_atomic(path, dirs, strlen(dirs));
    free(path);
    return ok;
}

bool Install_IsInstalled(const char *const data_dir, const char *const id)
{
    char *const path = marker_path(data_dir, id);
    const bool ok = file_exists(path);
    free(path);
    return ok;
}

// ----------------------------------------------------------- uninstalling

// The directories an installed game's archive wrote into, and its own.
static char *dirs_of(const char *const data_dir, const char *const id, const char *const mod)
{
    char *const path = marker_path(data_dir, id);
    char *marker = NULL;
    if (!read_file(path, &marker, NULL)) {
        marker = xstrdup("");
    }
    free(path);
    if (strncmp(marker, "games/", 6) != 0) {
        // Installed by a launcher that did not note them: the expansions
        // bring the music of the game they expand.
        free(marker);
        marker = xstrdup(!strcmp(id, "tr1-ub")   ? "games/tr1/music/\n"
                             : !strcmp(id, "tr2-gm") ? "games/tr2/music/\n"
                                                     : "");
    }
    char *const dirs = xasprintf("games/%s/\n%s", mod, marker);
    free(marker);
    return dirs;
}

// The directories of every installed game but one.
static char *dirs_of_others(const char *const data_dir, const char *const id)
{
    char *all = xstrdup("");
    char *const path = xasprintf("%s/installed", data_dir);
    DIR *const dir = opendir(path);
    free(path);
    if (dir == NULL) {
        return all;
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.' || strcmp(entry->d_name, id) == 0) {
            continue;
        }
        // Every game's directory is named as its id is.
        char *const dirs = dirs_of(data_dir, entry->d_name, entry->d_name);
        char *const next = xasprintf("%s%s", all, dirs);
        free(dirs);
        free(all);
        all = next;
    }
    closedir(dir);
    return all;
}

typedef struct {
    const char *root;
    // The directories to leave alone.
    const char *keep;
    bool remove;
    int64_t size;
    bool ok;
} SWEEP;

// Goes through a file or directory, named by its path from root, counting
// what taking it away frees and, when asked, taking it away.
static void sweep(SWEEP *const s, const char *const relative)
{
    char *const path = xasprintf("%s/%s", s->root, relative);
    struct stat st;
    if (lstat(path, &st) != 0) {
        s->ok = s->ok && errno == ENOENT;
    } else if (S_ISDIR(st.st_mode)) {
        DIR *const dir = opendir(path);
        struct dirent *entry;
        while (dir != NULL && (entry = readdir(dir)) != NULL) {
            if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
                char *const child = xasprintf("%s/%s", relative, entry->d_name);
                sweep(s, child);
                free(child);
            }
        }
        if (dir != NULL) {
            closedir(dir);
        }
        s->ok = s->ok && dir != NULL;
        // Stays when something in it does.
        if (s->remove && rmdir(path) != 0 && errno != ENOTEMPTY && errno != EEXIST) {
            s->ok = false;
        }
    } else if (!in_dirs(s->keep, relative)) {
        // A file shared with the TRX port frees nothing.
        s->size += st.st_nlink == 1 ? st.st_size : 0;
        if (s->remove && unlink(path) != 0) {
            s->ok = false;
        }
    }
    free(path);
}

static SWEEP sweep_game(
    const char *const data_dir, const char *const id, const char *const mod, const bool remove)
{
    char *const root = xasprintf("%s/trx", data_dir);
    char *const dirs = dirs_of(data_dir, id, mod);
    char *const keep = dirs_of_others(data_dir, id);
    SWEEP s = { .root = root, .keep = keep, .remove = remove, .ok = true };
    if (remove) {
        // First, so that a game half gone is never offered to play.
        char *const marker = marker_path(data_dir, id);
        s.ok = unlink(marker) == 0 || errno == ENOENT;
        free(marker);
    }
    if (s.ok) {
        char *rest = dirs;
        char *done = xstrdup("");
        for (char *line = strsep(&rest, "\n"); line != NULL; line = strsep(&rest, "\n")) {
            const size_t length = strlen(line);
            if (length <= strlen("games/") || !is_safe_relative_path(line) || in_dirs(done, line)) {
                continue;
            }
            add_dir(&done, line, length);
            line[length - 1] = '\0';
            sweep(&s, line);
        }
        free(done);
        s.keep = "";
        char *const extras[] = {
            xasprintf("cache/%s", mod),
            xasprintf("../levels/%s.json", mod),
            xasprintf("../downloads/%s.zip", id),
            xasprintf("../downloads/%s.zip.part", id),
            xasprintf("../downloads/%s.zip.etag", id),
        };
        for (size_t i = 0; i < ARRAY_SIZE(extras); i++) {
            sweep(&s, extras[i]);
            free(extras[i]);
        }
    }
    free(keep);
    free(dirs);
    free(root);
    s.root = s.keep = NULL;
    return s;
}

bool Install_Uninstall(const char *const data_dir, const char *const id, const char *const mod)
{
    // Both name directories: never one above theirs.
    if (!is_safe_relative_path(id) || !is_safe_relative_path(mod) || strchr(id, '/') || strchr(mod, '/')) {
        return false;
    }
    const SWEEP s = sweep_game(data_dir, id, mod, true);
    log_info("uninstalled %s: %lld bytes freed%s", id, (long long)s.size, s.ok ? "" : ", some files stayed");
    return s.ok;
}

int64_t Install_UninstallSize(const char *const data_dir, const char *const id, const char *const mod)
{
    if (!is_safe_relative_path(id) || !is_safe_relative_path(mod) || strchr(id, '/') || strchr(mod, '/')) {
        return 0;
    }
    return sweep_game(data_dir, id, mod, false).size;
}
