#include "install.h"

#include "util.h"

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

bool Install_Archive(
    const char *const zip_path, const char *const root,
    int (*const progress)(int share), INSTALL_ERROR *const error)
{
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

bool Install_MarkInstalled(const char *const data_dir, const char *const id)
{
    char *const path = marker_path(data_dir, id);
    const bool ok = write_file_atomic(path, "1\n", 2);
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
