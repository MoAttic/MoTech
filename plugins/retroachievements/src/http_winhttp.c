#include "http.h"

#include <stdlib.h>
#include <string.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>

#include "ledger.h"
#include "motech/text.h"
#include "thread.h"

/** The most characters of a host, a path and the header lines of a request. */
static constexpr DWORD HOST_CAP = 256;
static constexpr DWORD PATH_CAP = 2048;
static constexpr size_t HEADERS_CAP = 1024;

/** How long each step of a request may take, in milliseconds. */
static constexpr int CONNECT_MS = 10000;
static constexpr int ANSWER_MS = 30000;

/** The bytes that one read asks for. */
static constexpr DWORD READ_BYTES = 16384;

/** An open client. The monitor guards request and cancelled, which two threads use. A cancel closes
 * the request, and that ends the call which waits on it. */
typedef struct Client {
    HINTERNET session;
    MoTechRaMonitor *monitor;
    HINTERNET request;
    bool cancelled;
} Client;

/** Turns UTF-8 into wide text that fits. */
static bool widen(const char *text, wchar_t *out, size_t cap) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out, (int)cap) != 0;
}

/** Shows the request to a cancel. Returns false and closes it when the cancel came before. */
static bool publish(Client *client, HINTERNET request) {
    motech_ra_enter(client->monitor);
    const bool open = !client->cancelled;
    client->request = open ? request : nullptr;
    motech_ra_leave(client->monitor);
    if (!open) {
        (void)WinHttpCloseHandle(request);
    }
    return open;
}

/** Closes the published request unless a cancel did. */
static void retire(Client *client) {
    motech_ra_enter(client->monitor);
    HINTERNET request = client->request;
    client->request = nullptr;
    motech_ra_leave(client->monitor);
    if (request != nullptr) {
        (void)WinHttpCloseHandle(request);
    }
}

/** Adds the rest of the answer to the response. */
static bool read_body(HINTERNET request, MoTechRetroAchievementsResponse *response) {
    for (;;) {
        DWORD got = 0;
        if (response->size > MOTECH_RA_FILE_MAX) {
            return false;
        }
        char *grown = realloc(response->body, response->size + READ_BYTES);
        if (grown == nullptr) {
            return false;
        }
        response->body = grown;
        if (WinHttpReadData(request, grown + response->size, READ_BYTES, &got) == 0) {
            return false;
        }
        if (got == 0) {
            return true;
        }
        response->size += got;
    }
}

/** Writes the header lines of a request. */
static bool write_headers(const MoTechRetroAchievementsRequest *request, wchar_t *out) {
    char lines[HEADERS_CAP];
    int status = motech_text_format(lines, sizeof lines, "User-Agent: %s\r\n", request->user_agent);
    if (status == MOTECH_OK && request->body != nullptr) {
        const size_t used = strlen(lines);
        status = motech_text_format(lines + used, sizeof lines - used, "Content-Type: %s\r\n",
                                    request->content_type);
    }
    return status == MOTECH_OK && widen(lines, out, HEADERS_CAP);
}

/** Sends an open request and reads the answer. */
static bool exchange(HINTERNET handle, const MoTechRetroAchievementsRequest *request,
                     MoTechRetroAchievementsResponse *response) {
    wchar_t headers[HEADERS_CAP];
    DWORD no_redirect = WINHTTP_DISABLE_REDIRECTS;
    DWORD status = 0;
    DWORD size = sizeof status;
    if (!write_headers(request, headers) ||
        WinHttpSetOption(handle, WINHTTP_OPTION_DISABLE_FEATURE, &no_redirect,
                         sizeof no_redirect) == 0) {
        return false;
    }
    char *body = request->body != nullptr ? strdup(request->body) : nullptr;
    const DWORD length = body != nullptr ? (DWORD)strlen(body) : 0;
    bool done = WinHttpSendRequest(handle, headers, (DWORD)-1, body, length, length, 0) != 0 &&
                WinHttpReceiveResponse(handle, nullptr) != 0;
    if (body != nullptr) {
        SecureZeroMemory(body, length); /* it can hold a password */
        free(body);
    }
    done = done && WinHttpQueryHeaders(
                       handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                       WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) != 0;
    done = done && read_body(handle, response);
    response->status = (int)status;
    return done;
}

/** Opens the request on a connection and makes the exchange. */
static bool ask(Client *client, HINTERNET connection, const wchar_t *path,
                const MoTechRetroAchievementsRequest *request,
                MoTechRetroAchievementsResponse *response) {
    HINTERNET handle =
        WinHttpOpenRequest(connection, request->body != nullptr ? L"POST" : L"GET", path, nullptr,
                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (handle == nullptr || !publish(client, handle)) {
        return false;
    }
    const bool done = exchange(handle, request, response);
    retire(client);
    return done;
}

/** Sends one request and waits for the answer. */
static int winhttp_send(void *self, const MoTechRetroAchievementsRequest *request,
                        MoTechRetroAchievementsResponse *response) {
    Client *client = self;
    wchar_t url[PATH_CAP];
    wchar_t host[HOST_CAP];
    wchar_t path[PATH_CAP];
    URL_COMPONENTS parts = {.dwStructSize = sizeof parts,
                            .lpszHostName = host,
                            .dwHostNameLength = HOST_CAP,
                            .lpszUrlPath = path,
                            .dwUrlPathLength = PATH_CAP};
    if (!widen(request->url, url, PATH_CAP) || WinHttpCrackUrl(url, 0, 0, &parts) == 0) {
        return MOTECH_ERR_INVALID;
    }
    if (parts.nScheme != INTERNET_SCHEME_HTTPS) {
        return MOTECH_ERR_INVALID;
    }
    HINTERNET connection = WinHttpConnect(client->session, host, parts.nPort, 0);
    if (connection == nullptr) {
        return MOTECH_ERR_IO;
    }
    const bool done = ask(client, connection, path, request, response);
    (void)WinHttpCloseHandle(connection);
    return done ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Ends the running request and every later one. */
static void winhttp_cancel(void *self) {
    Client *client = self;
    motech_ra_enter(client->monitor);
    client->cancelled = true;
    motech_ra_leave(client->monitor);
    retire(client);
}

int motech_ra_system_http_open(MoTechRetroAchievementsHttp *out) {
    Client *client = calloc(1, sizeof *client);
    if (client == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    client->monitor = motech_ra_monitor_create();
    client->session = WinHttpOpen(nullptr, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    *out = (MoTechRetroAchievementsHttp){MOTECH_TABLE_HEADER(MoTechRetroAchievementsHttp), client,
                                         winhttp_send, winhttp_cancel};
    const bool open = client->monitor != nullptr && client->session != nullptr;
    if (!open ||
        WinHttpSetTimeouts(client->session, CONNECT_MS, CONNECT_MS, ANSWER_MS, ANSWER_MS) == 0) {
        motech_ra_system_http_close(out);
        return MOTECH_ERR_UNSUPPORTED;
    }
    return MOTECH_OK;
}

void motech_ra_system_http_close(MoTechRetroAchievementsHttp *http) {
    Client *client = http->self;
    if (client->session != nullptr) {
        (void)WinHttpCloseHandle(client->session);
    }
    motech_ra_monitor_destroy(client->monitor);
    free(client);
}
