#include "http.h"

#include <dlfcn.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ledger.h"
#include "motech/text.h"

/* libcurl opens at run time, so a program starts without it and a build needs no header of it. The
 * numbers below are part of its stable ABI. */

/** The options and results of libcurl that the plugin uses. */
enum {
    CURL_ALL = 3,
    CURL_WRITE_DATA = 10001,
    CURL_URL = 10002,
    CURL_POST_FIELDS = 10015,
    CURL_USER_AGENT = 10018,
    CURL_HTTP_HEADER = 10023,
    CURL_XFER_DATA = 10057,
    CURL_WRITE_FUNCTION = 20011,
    CURL_XFER_FUNCTION = 20219,
    CURL_NO_PROGRESS = 43,
    CURL_NO_SIGNAL = 99,
    CURL_TIMEOUT_MS = 155,
    CURL_CONNECT_TIMEOUT_MS = 156,
    CURL_PROTOCOLS = 181,
    CURL_INFO_STATUS = 0x200002
};

/** The bit of HTTPS among the protocols, so no other one is ever used. */
static constexpr intptr_t ONLY_HTTPS = 2;

/** How long a request and its connection may take, in milliseconds. */
static constexpr intptr_t REQUEST_MS = 30000;
static constexpr intptr_t CONNECT_MS = 10000;

/** The bytes of one header line. */
static constexpr size_t HEADER_BYTES = 128;

/** The functions of libcurl. Its option values are pointers or numbers of the width of one. */
typedef struct Curl {
    int (*global_init)(intptr_t flags);
    void *(*easy_init)(void);
    int (*easy_setopt)(void *easy, int option, ...);
    int (*easy_perform)(void *easy);
    int (*easy_getinfo)(void *easy, int info, ...);
    void (*easy_cleanup)(void *easy);
    void *(*slist_append)(void *list, const char *text);
    void (*slist_free_all)(void *list);
} Curl;

/** An open client. cancelled is the one member that two threads use. */
typedef struct Client {
    Curl curl;
    void *library;
    atomic_bool cancelled;
} Client;

/** Copies the address of a function out of the library. */
static bool find(void *library, const char *name, void *function, size_t size) {
    void *address = dlsym(library, name);
    if (address == nullptr || size != sizeof address) {
        return false;
    }
    memcpy(function, &address, size);
    return true;
}

/** Finds every function that the client uses. */
static bool find_all(void *library, Curl *curl) {
    const struct {
        const char *name;
        void *function;
    } wanted[] = {
        {"curl_global_init", &curl->global_init},   {"curl_easy_init", &curl->easy_init},
        {"curl_easy_setopt", &curl->easy_setopt},   {"curl_easy_perform", &curl->easy_perform},
        {"curl_easy_getinfo", &curl->easy_getinfo}, {"curl_easy_cleanup", &curl->easy_cleanup},
        {"curl_slist_append", &curl->slist_append}, {"curl_slist_free_all", &curl->slist_free_all}};
    for (size_t i = 0; i < sizeof wanted / sizeof wanted[0]; i++) {
        if (!find(library, wanted[i].name, wanted[i].function, sizeof curl->easy_init)) {
            return false;
        }
    }
    return true;
}

/** Opens the library under one of the names that systems give it. */
static void *open_library(void) {
    static const char *const names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.4.dylib",
                                        "libcurl.so"};
    void *library = nullptr;
    for (size_t i = 0; library == nullptr && i < sizeof names / sizeof names[0]; i++) {
        library = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    }
    return library;
}

/** Adds received bytes to the answer. Another count than the given one ends the request. */
static size_t receive(const char *bytes, size_t size, size_t count, void *context) {
    MoTechRetroAchievementsResponse *response = context;
    const size_t more = size * count;
    if (more == 0 || more > MOTECH_RA_FILE_MAX - response->size) {
        return 0;
    }
    char *grown = realloc(response->body, response->size + more);
    if (grown == nullptr) {
        return 0;
    }
    memcpy(grown + response->size, bytes, more);
    response->body = grown;
    response->size += more;
    return more;
}

/** Ends a request once the client was cancelled. libcurl asks at least once a second. */
static int progress(void *context, [[maybe_unused]] int64_t down_all, [[maybe_unused]] int64_t down,
                    [[maybe_unused]] int64_t up_all, [[maybe_unused]] int64_t up) {
    Client *client = context;
    return atomic_load(&client->cancelled) ? 1 : 0;
}

/** Sets what every request has in common. */
static bool set_common(Client *client, void *easy, MoTechRetroAchievementsResponse *response) {
    const Curl *curl = &client->curl;
    int refused = curl->easy_setopt(easy, CURL_PROTOCOLS, ONLY_HTTPS);
    refused |= curl->easy_setopt(easy, CURL_NO_SIGNAL, (intptr_t)1);
    refused |= curl->easy_setopt(easy, CURL_NO_PROGRESS, (intptr_t)0);
    refused |= curl->easy_setopt(easy, CURL_TIMEOUT_MS, REQUEST_MS);
    refused |= curl->easy_setopt(easy, CURL_CONNECT_TIMEOUT_MS, CONNECT_MS);
    refused |= curl->easy_setopt(easy, CURL_XFER_FUNCTION, progress);
    refused |= curl->easy_setopt(easy, CURL_XFER_DATA, (void *)client);
    refused |= curl->easy_setopt(easy, CURL_WRITE_FUNCTION, receive);
    refused |= curl->easy_setopt(easy, CURL_WRITE_DATA, (void *)response);
    return refused == 0;
}

/** Sets what one request asks. The header list lives until the request ends. */
static bool set_request(const Curl *curl, void *easy, const MoTechRetroAchievementsRequest *request,
                        void **headers) {
    int refused = curl->easy_setopt(easy, CURL_URL, request->url);
    refused |= curl->easy_setopt(easy, CURL_USER_AGENT, request->user_agent);
    if (request->body != nullptr) {
        char header[HEADER_BYTES];
        if (motech_text_format(header, sizeof header, "Content-Type: %s", request->content_type) !=
            MOTECH_OK) {
            return false;
        }
        *headers = curl->slist_append(nullptr, header);
        refused |= *headers == nullptr ? 1 : 0;
        refused |= curl->easy_setopt(easy, CURL_POST_FIELDS, request->body);
        refused |= curl->easy_setopt(easy, CURL_HTTP_HEADER, *headers);
    }
    return refused == 0;
}

/** Sends one request and waits for the answer. */
static int curl_send(void *self, const MoTechRetroAchievementsRequest *request,
                     MoTechRetroAchievementsResponse *response) {
    Client *client = self;
    const Curl *curl = &client->curl;
    void *easy = atomic_load(&client->cancelled) ? nullptr : curl->easy_init();
    if (easy == nullptr) {
        return MOTECH_ERR_IO;
    }
    void *headers = nullptr;
    intptr_t status = 0;
    bool done = set_common(client, easy, response) && set_request(curl, easy, request, &headers);
    done = done && curl->easy_perform(easy) == 0;
    done = done && curl->easy_getinfo(easy, CURL_INFO_STATUS, &status) == 0;
    curl->easy_cleanup(easy);
    curl->slist_free_all(headers);
    response->status = (int)status;
    return done ? MOTECH_OK : MOTECH_ERR_IO;
}

/** Ends the running request and every later one. */
static void curl_cancel(void *self) {
    Client *client = self;
    atomic_store(&client->cancelled, true);
}

int motech_ra_system_http_open(MoTechRetroAchievementsHttp *out) {
    Client *client = calloc(1, sizeof *client);
    if (client == nullptr) {
        return MOTECH_ERR_NOMEM;
    }
    client->library = open_library();
    const bool found = client->library != nullptr && find_all(client->library, &client->curl);
    if (!found || client->curl.global_init(CURL_ALL) != 0) {
        free(client); /* the library stays, since its own libraries do not all survive an unload */
        return MOTECH_ERR_UNSUPPORTED;
    }
    *out = (MoTechRetroAchievementsHttp){MOTECH_TABLE_HEADER(MoTechRetroAchievementsHttp), client,
                                         curl_send, curl_cancel};
    return MOTECH_OK;
}

void motech_ra_system_http_close(MoTechRetroAchievementsHttp *http) {
    free(http->self);
}
