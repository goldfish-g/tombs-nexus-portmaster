#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

void log_info(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

void *xmalloc(size_t size);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *text);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// Creates a directory and its parents; true when it exists afterwards.
bool make_dirs(const char *path);
// Creates the directories a file's path leads through.
bool make_parent_dirs(const char *path);
bool file_exists(const char *path);
bool dir_exists(const char *path);
// The file's size, or -1 when it cannot be read.
int64_t file_size(const char *path);
// Reads a whole file, with a terminating zero after its contents.
bool read_file(const char *path, char **data, size_t *size);
// Writes a whole file through a temporary one, so a crash leaves either the
// old contents or the new.
bool write_file_atomic(const char *path, const void *data, size_t size);
// Copies a file through a temporary one, keeping the source's mode.
bool copy_file(const char *from, const char *to);
// Removes a file or a directory with everything in it.
bool remove_tree(const char *path);

// Whether a path from an archive or a list stays inside the directory it is
// relative to: no absolute paths, no "..", no empty or hidden tricks.
bool is_safe_relative_path(const char *path);

// A human-readable size, such as "185 MB".
void format_size(char *out, size_t out_size, int64_t bytes);
