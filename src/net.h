#pragma once

// HTTP for the Tombs Nexus server, through libcurl. Every call blocks, so
// the launcher makes them from a worker thread (task.h).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    // The HTTP status, or 0 when no answer came.
    long status;
    char *body;
    size_t body_size;
    // The session cookie the answer set: NULL when it set none, an empty
    // string when it cleared it.
    char *session;
    // What went wrong below HTTP, such as no network.
    char error[256];
} NET_RESPONSE;

bool Net_Init(const char *ca_file);
void Net_Shutdown(void);

// The session the requests carry; NULL or empty for none.
void Net_SetSession(const char *token);

// A request whose body, when given, is JSON.
bool Net_Request(
    const char *method, const char *url, const char *json_body,
    NET_RESPONSE *response);

// A request with a body of any type, such as a save file; content_type NULL
// sends none. The answer's body may hold any bytes: body_size says how many.
bool Net_Send(
    const char *method, const char *url, const char *content_type,
    const void *body, size_t body_size, NET_RESPONSE *response);

// Called while downloading; a non-zero answer stops the download.
typedef int (*NET_PROGRESS_FUNC)(void *user, int64_t done, int64_t total);

// Downloads to path, resuming what path.part holds when the server still has
// the same file, and moves the finished file into place.
bool Net_Download(
    const char *url, const char *path, NET_PROGRESS_FUNC progress, void *user,
    NET_RESPONSE *response);

void Net_FreeResponse(NET_RESPONSE *response);
