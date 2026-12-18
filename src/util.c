#include "util.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void log_line(const char *level, const char *fmt, va_list args)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    struct tm tm;
    localtime_r(&now.tv_sec, &tm);
    fprintf(
        stderr, "%02d:%02d:%02d.%03ld %s ", tm.tm_hour, tm.tm_min, tm.tm_sec,
        now.tv_nsec / 1000000, level);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
    fflush(stderr);
}

void log_info(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    log_line("INF", fmt, args);
    va_end(args);
}

void log_error(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    log_line("ERR", fmt, args);
    va_end(args);
}

static void out_of_memory(void)
{
    fputs("out of memory\n", stderr);
    abort();
}

void *xmalloc(const size_t size)
{
    void *const ptr = malloc(size ? size : 1);
    if (ptr == NULL) {
        out_of_memory();
    }
    return ptr;
}

void *xcalloc(const size_t count, const size_t size)
{
    void *const ptr = calloc(count ? count : 1, size ? size : 1);
    if (ptr == NULL) {
        out_of_memory();
    }
    return ptr;
}

void *xrealloc(void *const ptr, const size_t size)
{
    void *const result = realloc(ptr, size ? size : 1);
    if (result == NULL) {
        out_of_memory();
    }
    return result;
}

char *xstrdup(const char *const text)
{
    const size_t size = strlen(text) + 1;
    char *const copy = xmalloc(size);
    memcpy(copy, text, size);
    return copy;
}

char *xasprintf(const char *const fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    va_list again;
    va_copy(again, args);
    const int size = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    char *const result = xmalloc((size_t)size + 1);
    vsnprintf(result, (size_t)size + 1, fmt, again);
    va_end(again);
    return result;
}

bool make_dirs(const char *const path)
{
    char *const copy = xstrdup(path);
    for (char *p = copy + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                free(copy);
                return false;
            }
            *p = '/';
        }
    }
    const bool ok = mkdir(copy, 0755) == 0 || errno == EEXIST;
    free(copy);
    return ok && dir_exists(path);
}

bool make_parent_dirs(const char *const path)
{
    char *const copy = xstrdup(path);
    char *const slash = strrchr(copy, '/');
    bool ok = true;
    if (slash != NULL && slash != copy) {
        *slash = '\0';
        ok = make_dirs(copy);
    }
    free(copy);
    return ok;
}

bool file_exists(const char *const path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

bool dir_exists(const char *const path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int64_t file_size(const char *const path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    return (int64_t)st.st_size;
}

bool read_file(const char *const path, char **const data, size_t *const size)
{
    FILE *const file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    size_t capacity = 64 * 1024;
    size_t used = 0;
    char *buffer = xmalloc(capacity + 1);
    for (;;) {
        const size_t got = fread(buffer + used, 1, capacity - used, file);
        used += got;
        if (used < capacity) {
            break;
        }
        capacity *= 2;
        buffer = xrealloc(buffer, capacity + 1);
    }
    const bool failed = ferror(file) != 0;
    fclose(file);
    if (failed) {
        free(buffer);
        return false;
    }
    buffer[used] = '\0';
    *data = buffer;
    if (size != NULL) {
        *size = used;
    }
    return true;
}

static bool write_all(const int fd, const void *const data, const size_t size)
{
    const char *p = data;
    size_t left = size;
    while (left > 0) {
        const ssize_t wrote = write(fd, p, left);
        if (wrote < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        p += wrote;
        left -= (size_t)wrote;
    }
    return true;
}

bool write_file_atomic(
    const char *const path, const void *const data, const size_t size)
{
    if (!make_parent_dirs(path)) {
        return false;
    }
    char *const tmp = xasprintf("%s.tmp", path);
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    bool ok = fd >= 0;
    if (ok) {
        ok = write_all(fd, data, size) && fsync(fd) == 0;
        ok = close(fd) == 0 && ok;
    }
    ok = ok && rename(tmp, path) == 0;
    if (!ok) {
        unlink(tmp);
    }
    free(tmp);
    return ok;
}

bool copy_file(const char *const from, const char *const to)
{
    struct stat st;
    if (stat(from, &st) != 0 || !make_parent_dirs(to)) {
        return false;
    }
    const int in = open(from, O_RDONLY);
    if (in < 0) {
        return false;
    }
    char *const tmp = xasprintf("%s.tmp", to);
    const int out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777);
    bool ok = out >= 0;
    char buffer[64 * 1024];
    while (ok) {
        const ssize_t got = read(in, buffer, sizeof(buffer));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            ok = got == 0;
            break;
        }
        ok = write_all(out, buffer, (size_t)got);
    }
    close(in);
    if (out >= 0) {
        ok = close(out) == 0 && ok;
    }
    ok = ok && rename(tmp, to) == 0;
    if (!ok) {
        unlink(tmp);
    }
    free(tmp);
    return ok;
}

bool remove_tree(const char *const path)
{
    struct stat st;
    if (lstat(path, &st) != 0) {
        return errno == ENOENT;
    }
    if (!S_ISDIR(st.st_mode)) {
        return unlink(path) == 0;
    }
    DIR *const dir = opendir(path);
    if (dir == NULL) {
        return false;
    }
    bool ok = true;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
            continue;
        }
        char *const child = xasprintf("%s/%s", path, entry->d_name);
        ok = remove_tree(child) && ok;
        free(child);
    }
    closedir(dir);
    return rmdir(path) == 0 && ok;
}

bool is_safe_relative_path(const char *const path)
{
    if (path[0] == '\0' || path[0] == '/' || strchr(path, '\\') != NULL) {
        return false;
    }
    const char *segment = path;
    for (;;) {
        const char *const end = strchr(segment, '/');
        const size_t length = end ? (size_t)(end - segment) : strlen(segment);
        if (length == 0 && end != NULL) {
            return false;
        }
        if ((length == 1 && segment[0] == '.')
            || (length == 2 && segment[0] == '.' && segment[1] == '.')) {
            return false;
        }
        if (end == NULL) {
            return true;
        }
        segment = end + 1;
    }
}

void format_size(char *const out, const size_t out_size, const int64_t bytes)
{
    if (bytes >= 1000LL * 1000 * 1000) {
        snprintf(out, out_size, "%.1f GB", (double)bytes / 1e9);
    } else if (bytes >= 1000 * 1000) {
        snprintf(out, out_size, "%.0f MB", (double)bytes / 1e6);
    } else if (bytes >= 1000) {
        snprintf(out, out_size, "%.0f KB", (double)bytes / 1e3);
    } else {
        snprintf(out, out_size, "%lld B", (long long)bytes);
    }
}
