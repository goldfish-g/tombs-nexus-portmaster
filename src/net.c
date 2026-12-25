#include "net.h"

#include "util.h"

#include <SDL.h>
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SESSION_COOKIE "trxsuite_session"
#define USER_AGENT "TombsNexus-PortMaster/" NEXUS_VERSION

static char *m_CaFile = NULL;
static char *m_Session = NULL;
static SDL_mutex *m_SessionLock = NULL;

typedef struct {
    char *data;
    size_t size;
} BUFFER;

typedef struct {
    NET_RESPONSE *response;
    // Downloads only.
    FILE *file;
    int64_t resume_from;
    bool checked_status;
    char *etag;
    NET_PROGRESS_FUNC progress;
    void *user;
    BUFFER error_body;
} TRANSFER;

bool Net_Init(const char *const ca_file)
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        return false;
    }
    m_CaFile = ca_file ? xstrdup(ca_file) : NULL;
    m_SessionLock = SDL_CreateMutex();
    return m_SessionLock != NULL;
}

void Net_Shutdown(void)
{
    curl_global_cleanup();
    free(m_CaFile);
    free(m_Session);
    m_CaFile = NULL;
    m_Session = NULL;
    if (m_SessionLock != NULL) {
        SDL_DestroyMutex(m_SessionLock);
        m_SessionLock = NULL;
    }
}

void Net_SetSession(const char *const token)
{
    SDL_LockMutex(m_SessionLock);
    free(m_Session);
    m_Session = token && token[0] ? xstrdup(token) : NULL;
    SDL_UnlockMutex(m_SessionLock);
}

void Net_FreeResponse(NET_RESPONSE *const response)
{
    free(response->body);
    free(response->session);
    memset(response, 0, sizeof(*response));
}

static void buffer_append(BUFFER *const buffer, const void *data, size_t size)
{
    buffer->data = xrealloc(buffer->data, buffer->size + size + 1);
    memcpy(buffer->data + buffer->size, data, size);
    buffer->size += size;
    buffer->data[buffer->size] = '\0';
}

// The value of a header line if it names the header, else NULL.
static char *header_value(
    const char *const line, const size_t size, const char *const name)
{
    const size_t name_size = strlen(name);
    if (size <= name_size || strncasecmp(line, name, name_size) != 0
        || line[name_size] != ':') {
        return NULL;
    }
    const char *start = line + name_size + 1;
    const char *end = line + size;
    while (start < end && isspace((unsigned char)*start)) {
        start++;
    }
    while (end > start && isspace((unsigned char)end[-1])) {
        end--;
    }
    char *const value = xmalloc((size_t)(end - start) + 1);
    memcpy(value, start, (size_t)(end - start));
    value[end - start] = '\0';
    return value;
}

static size_t on_header(
    char *const line, const size_t one, const size_t count, void *const user)
{
    TRANSFER *const transfer = user;
    const size_t size = one * count;

    char *const cookie = header_value(line, size, "set-cookie");
    if (cookie != NULL) {
        const char *const prefix = SESSION_COOKIE "=";
        if (strncmp(cookie, prefix, strlen(prefix)) == 0) {
            const char *const value = cookie + strlen(prefix);
            const size_t length = strcspn(value, ";");
            free(transfer->response->session);
            transfer->response->session = xmalloc(length + 1);
            memcpy(transfer->response->session, value, length);
            transfer->response->session[length] = '\0';
        }
        free(cookie);
    }

    char *const etag = header_value(line, size, "etag");
    if (etag != NULL) {
        free(transfer->etag);
        transfer->etag = etag;
    }
    return size;
}

static size_t on_body(
    char *const data, const size_t one, const size_t count, void *const user)
{
    TRANSFER *const transfer = user;
    const size_t size = one * count;
    BUFFER buffer = {
        .data = transfer->response->body,
        .size = transfer->response->body_size,
    };
    buffer_append(&buffer, data, size);
    transfer->response->body = buffer.data;
    transfer->response->body_size = buffer.size;
    return size;
}

static struct curl_slist *common_headers(struct curl_slist *headers)
{
    SDL_LockMutex(m_SessionLock);
    if (m_Session != NULL) {
        char *const cookie = xasprintf("Cookie: %s=%s", SESSION_COOKIE, m_Session);
        headers = curl_slist_append(headers, cookie);
        free(cookie);
    }
    SDL_UnlockMutex(m_SessionLock);
    return headers;
}

static CURL *new_handle(const char *const url, TRANSFER *const transfer)
{
    CURL *const curl = curl_easy_init();
    if (curl == NULL) {
        return NULL;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https,http");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    if (m_CaFile != NULL) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, m_CaFile);
    }
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, transfer);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, transfer->response->error);
    return curl;
}

bool Net_Request(
    const char *const method, const char *const url, const char *const json_body,
    NET_RESPONSE *const response)
{
    return Net_Send(
        method, url, json_body ? "application/json" : NULL, json_body,
        json_body ? strlen(json_body) : 0, response);
}

bool Net_Send(
    const char *const method, const char *const url,
    const char *const content_type, const void *const body,
    const size_t body_size, NET_RESPONSE *const response)
{
    memset(response, 0, sizeof(*response));
    TRANSFER transfer = { .response = response };
    CURL *const curl = new_handle(url, &transfer);
    if (curl == NULL) {
        snprintf(response->error, sizeof(response->error), "curl failed to start");
        return false;
    }

    struct curl_slist *headers = common_headers(NULL);
    headers = curl_slist_append(headers, "Accept: application/json, application/octet-stream");
    if (content_type != NULL) {
        char header[128];
        snprintf(header, sizeof(header), "Content-Type: %s", content_type);
        headers = curl_slist_append(headers, header);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_size);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    }
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);

    const CURLcode result = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response->status);
    if (result != CURLE_OK && response->error[0] == '\0') {
        snprintf(
            response->error, sizeof(response->error), "%s",
            curl_easy_strerror(result));
    }
    free(transfer.etag);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (result != CURLE_OK) {
        log_error("%s %s: %s", method, url, response->error);
        return false;
    }
    return true;
}

static size_t on_download(
    char *const data, const size_t one, const size_t count, void *const user)
{
    TRANSFER *const transfer = user;
    const size_t size = one * count;

    if (!transfer->checked_status) {
        transfer->checked_status = true;
        const long status = transfer->response->status;
        if (status == 200 && transfer->resume_from > 0) {
            // The server sent the whole file again: start over.
            if (fflush(transfer->file) != 0
                || ftruncate(fileno(transfer->file), 0) != 0
                || fseek(transfer->file, 0, SEEK_SET) != 0) {
                return 0;
            }
            transfer->resume_from = 0;
        }
    }
    if (transfer->response->status != 200 && transfer->response->status != 206) {
        // An error page: keep it for the message, not in the file.
        buffer_append(&transfer->error_body, data, size);
        return size;
    }
    return fwrite(data, 1, size, transfer->file) == size ? size : 0;
}

static int on_progress(
    void *const user, const curl_off_t total, const curl_off_t done,
    const curl_off_t up_total, const curl_off_t up_done)
{
    (void)up_total;
    (void)up_done;
    TRANSFER *const transfer = user;
    if (transfer->progress == NULL) {
        return 0;
    }
    const int64_t all = total > 0 ? transfer->resume_from + total : 0;
    return transfer->progress(
        transfer->user, transfer->resume_from + done, all);
}

// Learns the status before the body arrives, so on_download knows whether
// the server resumed.
static size_t on_download_header(
    char *const line, const size_t one, const size_t count, void *const user)
{
    TRANSFER *const transfer = user;
    const size_t size = one * count;
    if (size > 5 && strncmp(line, "HTTP/", 5) == 0) {
        const char *const space = memchr(line, ' ', size);
        if (space != NULL) {
            transfer->response->status = strtol(space + 1, NULL, 10);
        }
    }
    return on_header(line, one, count, user);
}

bool Net_Download(
    const char *const url, const char *const path,
    const NET_PROGRESS_FUNC progress, void *const user,
    NET_RESPONSE *const response)
{
    memset(response, 0, sizeof(*response));
    char *const part_path = xasprintf("%s.part", path);
    char *const etag_path = xasprintf("%s.etag", path);
    make_parent_dirs(path);

    // Resume only what the server will vouch for: If-Range makes it send
    // the whole file again if it changed since.
    char *etag = NULL;
    int64_t resume_from = file_size(part_path);
    if (resume_from > 0 && !read_file(etag_path, &etag, NULL)) {
        resume_from = 0;
    }
    if (resume_from < 0) {
        resume_from = 0;
    }

    TRANSFER transfer = {
        .response = response,
        .resume_from = resume_from,
        .progress = progress,
        .user = user,
    };
    transfer.file = fopen(part_path, resume_from > 0 ? "ab" : "wb");
    bool ok = transfer.file != NULL;
    CURL *curl = NULL;
    struct curl_slist *headers = NULL;
    if (!ok) {
        snprintf(response->error, sizeof(response->error), "cannot write %s", part_path);
    } else {
        curl = new_handle(url, &transfer);
        ok = curl != NULL;
    }

    CURLcode result = CURLE_OK;
    if (ok) {
        headers = common_headers(NULL);
        if (resume_from > 0) {
            char *const range = xasprintf("Range: bytes=%lld-", (long long)resume_from);
            char *const if_range = xasprintf("If-Range: %s", etag);
            headers = curl_slist_append(headers, range);
            headers = curl_slist_append(headers, if_range);
            free(range);
            free(if_range);
            log_info("resuming %s from %lld", url, (long long)resume_from);
        }
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, on_download_header);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_download);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, on_progress);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
        // A stalled connection, as when the device sleeps, ends the
        // download; the next attempt resumes it.
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
        result = curl_easy_perform(curl);
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response->status);
        ok = result == CURLE_OK
            && (response->status == 200 || response->status == 206);
        if (result != CURLE_OK && response->error[0] == '\0') {
            snprintf(
                response->error, sizeof(response->error), "%s",
                curl_easy_strerror(result));
        }
    }

    if (transfer.file != NULL) {
        ok = fflush(transfer.file) == 0 && fsync(fileno(transfer.file)) == 0 && ok;
        ok = fclose(transfer.file) == 0 && ok;
    }
    // Keep the validator for the bytes on disk, to resume against it.
    if (transfer.etag != NULL) {
        write_file_atomic(etag_path, transfer.etag, strlen(transfer.etag));
    }
    if (ok) {
        ok = rename(part_path, path) == 0;
        unlink(etag_path);
    } else if (response->status >= 400) {
        // The server refused: nothing on disk is worth resuming.
        unlink(part_path);
        unlink(etag_path);
        free(response->body);
        response->body = transfer.error_body.data;
        response->body_size = transfer.error_body.size;
        transfer.error_body.data = NULL;
    }

    free(transfer.error_body.data);
    free(transfer.etag);
    free(etag);
    curl_slist_free_all(headers);
    if (curl != NULL) {
        curl_easy_cleanup(curl);
    }
    free(part_path);
    free(etag_path);
    return ok;
}
